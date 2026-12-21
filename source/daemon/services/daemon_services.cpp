/*
Copyright (C) 2026 ItsJokerZz

This program is free software; you can redistribute it and/or modify it
under the terms of the GNU General Public License as published by the
Free Software Foundation; either version 3, or (at your option) any
later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program; see the file COPYING. If not, see
<http://www.gnu.org/licenses/>.
*/

#include "daemon_services.hpp"

#include "aniketos_backend/aniketos_backend_compat.hpp"
#include "daemon_ops.hpp"
#include "globalconf.hpp"

#include <elfldr_remote.h>
#include <aniketos/distribution.h>
#include <aniketos/fs.h>
#include <aniketos/proc_query.h>
#include <aniketos/settings.hpp>

#include <atomic>
#include <cerrno>
#include <functional>
#include <mutex>
#include <signal.h>
#include <string>
#include <unistd.h>

namespace {

using aniketos::daemon::backend::port_open;

std::mutex g_service_mutex;
std::mutex g_settings_mutex;

constexpr int kReadyPollAttempts = 30;
constexpr int kStopRounds = 4;
constexpr int kExitPollAttempts = 20;
constexpr useconds_t kPollIntervalUs = 100 * 1000;
constexpr int kStopSignals[] = {SIGTERM, SIGKILL};

bool stack_is_shutting_down() {
  return g_stack_shutting_down.load(std::memory_order_acquire);
}

pid_t running_pid(const service_definition &service) {
  return aniketos_find_pid(service.file);
}

bool service_running(const service_definition &service) {
  return running_pid(service) > 0;
}

std::string running_message(const service_definition &service) {
  return std::string(service.key) + " running on port " +
         std::to_string(service.port);
}

std::string service_message(const service_definition &service,
                            const char *suffix) {
  return std::string(service.key) + suffix;
}

bool launch_service(const service_definition &service, std::string &message) {
  if (!elfldr_remote_aniketos_available()) {
    message = service_message(service, " loader is not ready");
    return false;
  }

  const std::string path =
      std::string(ANIKETOS_DIST_DATA_ROOT "/assets/") + service.file;
  if (!if_exists(path.c_str())) {
    message = "Cannot read " + path;
    return false;
  }

  if (elfldr_remote_aniketos_launch_file_get_pid(path.c_str(), nullptr) <= 1) {
    message = service_message(service, " failed to start");
    return false;
  }

  return true;
}

bool wait_until_ready(const service_definition &service) {
  for (int attempt = 0; attempt < kReadyPollAttempts; ++attempt) {
    if (service_running(service) && port_open(service.port))
      return true;
    usleep(kPollIntervalUs);
  }
  return false;
}

bool wait_for_exit(const service_definition &service, pid_t pid) {
  for (int attempt = 0;
       attempt < kExitPollAttempts && running_pid(service) == pid; ++attempt)
    usleep(kPollIntervalUs);
  return running_pid(service) != pid;
}

bool stop_service(const service_definition &service, std::string &message) {
  for (int round = 0; round < kStopRounds; ++round) {
    const pid_t pid = running_pid(service);
    if (pid <= 0)
      break;

    for (const int signal_number : kStopSignals) {
      if (kill(pid, signal_number) != 0 && errno != ESRCH) {
        message = service_message(service, " could not be stopped");
        return false;
      }
      if (wait_for_exit(service, pid))
        break;
    }

    if (running_pid(service) == pid) {
      message = service_message(service, " has not exited");
      return false;
    }
  }

  if (service_running(service)) {
    message = service_message(service, " is still served by another process");
    return false;
  }

  message = service_message(service, " disabled");
  return true;
}

bool start_service(const service_definition &service, std::string &message) {
  if (service_running(service)) {
    if (wait_until_ready(service)) {
      message = running_message(service);
      return true;
    }
    message = service_message(service, " did not open port ") +
              std::to_string(service.port);
    return false;
  }

  if (port_open(service.port)) {
    message = service_message(service, " port is already in use by another server");
    return false;
  }

  if (!launch_service(service, message))
    return false;

  if (wait_until_ready(service)) {
    message = running_message(service);
    return true;
  }

  message = service_message(service, " did not open port ") +
            std::to_string(service.port);

  std::string cleanup_message;
  if (!stop_service(service, cleanup_message))
    message += "; " + cleanup_message;

  return false;
}

bool aniketos::Settings::*service_setting(int id) {
  switch (id) {
  case WEBSRV:
    return &aniketos::Settings::services_websrv;
  case SHSRV:
    return &aniketos::Settings::services_shsrv;
  case GDBSRV:
    return &aniketos::Settings::services_gdbsrv;
  case RPCSRV:
    return &aniketos::Settings::services_rpcsrv;
  case FTPSRV:
    return &aniketos::Settings::services_ftpsrv;
  case KLOGSRV:
    return &aniketos::Settings::services_klogsrv;
  default:
    return nullptr;
  }
}

bool service_enabled(const aniketos::Settings &settings,
                     const service_definition &service) {
  const auto field = service_setting(service.id);
  return field != nullptr && settings.*field;
}

void set_service_field(aniketos::Settings &settings, int id, bool enabled) {
  if (const auto field = service_setting(id))
    settings.*field = enabled;
}

bool set_service_enabled(int id, bool wanted, std::string &message) {
  const service_definition *service = service_for(id);
  if (!service) {
    message = "No payload is available for this service ID";
    return false;
  }

  std::lock_guard<std::mutex> lock(g_service_mutex);
  if (stack_is_shutting_down()) {
    message = "Shutdown in progress";
    return false;
  }

  const bool was_running = service_running(*service);
  const bool operation_ok =
      wanted ? start_service(*service, message)
             : stop_service(*service, message);
  if (!operation_ok)
    return false;

  if (!persist_settings(
          [id, wanted](aniketos::Settings &settings) {
            set_service_field(settings, id, wanted);
          },
          message)) {
    if (was_running != wanted) {
      std::string rollback_message;
      if (was_running)
        (void)start_service(*service, rollback_message);
      else
        (void)stop_service(*service, rollback_message);
    }
    return false;
  }

  return true;
}

}

bool persist_settings(const std::function<void(aniketos::Settings &)> &change,
                      std::string &error) {
  std::lock_guard<std::mutex> lock(g_settings_mutex);
  aniketos::Settings settings{};
  const bool loaded = aniketos::settings_load(&settings);
  if (!loaded && aniketos::settings_config_newest_mtime() != 0) {
    error = "Cannot read config.ini";
    return false;
  }

  change(settings);
  if (!aniketos::settings_save(settings)) {
    error = "Could not save settings";
    return false;
  }

  g_settings.store(settings);
  SettingsNoteDiskWritten();
  return true;
}

void *services_startup_thread(void *args) {
  (void)args;

  while (!stack_is_shutting_down() && !elfldr_remote_aniketos_available())
    sleep(1);
  if (stack_is_shutting_down())
    return nullptr;

  start_services();
  return nullptr;
}

void start_services() {
  std::lock_guard<std::mutex> lock(g_service_mutex);
  for (const service_definition &service : service_payloads) {
    if (stack_is_shutting_down())
      return;

    const aniketos::Settings settings = g_settings.snapshot();
    if (!service_enabled(settings, service))
      continue;

    std::string message;
    (void)start_service(service, message);
  }
}

void shutdown_services() {
  std::lock_guard<std::mutex> lock(g_service_mutex);
  for (const service_definition &service : service_payloads) {
    if (!service_running(service))
      continue;

    std::string message;
    (void)stop_service(service, message);
  }
}

bool set_service_by_key(const std::string &key, bool wanted,
                        std::string &message) {
  for (const service_definition &service : service_payloads) {
    if (key == service.key)
      return set_service_enabled(service.id, wanted, message);
  }

  message = "Unknown service";
  return false;
}
