/* Copyright (C) 2025 OnionHEN / LightningMods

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
<http://www.gnu.org/licenses/>.  */

#include <aniketos/distribution.h>
#include <aniketos/notify.h>
#include <aniketos/proc_query.h>
#include <aniketos/ready.h>

#include "aniketos_backend/aniketos_package.hpp"
#include "app_lifecycle_runtime.hpp"
#include "daemon_boot_guard.hpp"
#include "daemon_mounts.hpp"
#include "daemon_ops.hpp"
#include "daemon_services.hpp"
#include "globalconf.hpp"
#include "ipc.hpp"
#include "launcher.hpp"
#include "plugin_ipc_server.hpp"
#include "plugin_manager_runtime.hpp"
#include "sprx_plugin_manager_runtime.hpp"
#include "startup_navigation.hpp"

#include <cstddef>
#include <cstdint>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <string>
#include <sys/syscall.h>
#include <unistd.h>

#include <ps5/payload.h>

extern "C" {
int sceKernelSendNotificationRequest(int32_t device, void *req, size_t size,
                                     int32_t blocking);
int sceSystemServiceGetAppIdOfRunningBigApp(void);
int sceNetCtlInit();
int sceUserServiceInitialize(const int *priority);
int sceKernelGetProcessName(int pid, char *name);
int sceKernelGetAppInfo(int pid, void *info);
int sceNotificationSend(int userId, bool isLogged, const char *payload);
}

uintptr_t kernel_base = 0;

namespace {

constexpr int kUserServicePriority = 256;
constexpr int kCrashSignalRangeEnd = 12;

void crash_signal_handler(int signal_number) {
  const bool first = is_handler_enabled;
  is_handler_enabled = false;
  const int fd = open(ANIKETOS_DIST_CRASH_LOG_PATH,
                      O_WRONLY | O_CREAT | O_TRUNC, 0644);
  if (fd >= 0) {
    char line[48];
    std::snprintf(line, sizeof(line), "signal %d\n", signal_number);
    (void)write(fd, line, std::strlen(line));
    close(fd);
  }
  if (first)
    aniketos_notify(true, "notify.crash.main", ANIKETOS_DIST_ISSUES_URL);
  _exit(128 + signal_number);
}

void install_crash_handlers() {
  struct sigaction action {};
  action.sa_handler = crash_signal_handler;
  sigemptyset(&action.sa_mask);
  action.sa_flags = 0;
  for (int signal_number = 1; signal_number < kCrashSignalRangeEnd;
       ++signal_number)
    sigaction(signal_number, &action, nullptr);
}

void start_detached_thread(void *(*entry)(void *)) {
  pthread_t thread {};
  if (pthread_create(&thread, nullptr, entry, nullptr) != 0)
    return;
  pthread_detach(thread);
}

void start_worker_threads(pthread_t *ipc_thread) {
  if (pthread_create(ipc_thread, nullptr, IPC_loop, nullptr) != 0)
    *ipc_thread = nullptr;
  (void)aniketos::daemon::plugin_ipc::start();
  aniketos::daemon::sprx_plugins::start();
  aniketos::daemon::plugins::start();
  start_detached_thread(control_tcp_loop);
  start_detached_thread(runtime_supervisor_thread);
  start_detached_thread(fan_maintenance_thread);
  start_detached_thread(fps_sampler_thread);
  start_detached_thread(vsync_fps_sampler_thread);
  start_detached_thread(system_language_poll_thread);
  start_detached_thread(resume_recovery_thread);
  start_detached_thread(services_startup_thread);
  start_detached_thread(mounts_maintenance_thread);
  pthread_t app_jailbreak_thread {};
  if (!app_jailbreak_runtime_start(&app_jailbreak_thread)) {
    aniketos::daemon::app_lifecycle::stop();
  } else {
    pthread_detach(app_jailbreak_thread);
    pthread_t lifecycle_thread {};
    if (pthread_create(&lifecycle_thread, nullptr,
                       app_lifecycle_listener_thread, nullptr) == 0) {
      pthread_detach(lifecycle_thread);
    } else {
      aniketos::daemon::app_lifecycle::stop();
    }
  }
}

[[noreturn]] void ipc_supervisor_loop(pthread_t *ipc_thread) {
  for (;;) {
    if (*ipc_thread != nullptr) {
      pthread_join(*ipc_thread, nullptr);
      *ipc_thread = nullptr;
    }
    if (pthread_create(ipc_thread, nullptr, IPC_loop, nullptr) != 0)
      *ipc_thread = nullptr;
    sleep(1);
  }
}

}

int launchApp(const char *titleId) {
  int user_id = 0;
  const int user_result = sceUserServiceGetForegroundUser(&user_id);
  if (user_result != 0)
    return user_result;

  LncAppParam param{sizeof(LncAppParam), user_id, 0, 0, Flag_None};

  const int result = sceLncUtilLaunchApp(titleId, nullptr, &param);
  if (result >= 0)
    return result;

  if (static_cast<uint32_t>(result) == SCE_LNC_ERROR_APP_NOT_FOUND)
    aniketos_notify(true, "notify.app.not_found", titleId);
  return result;
}

int main() {
  (void)syscall(SYS_thr_set_name, -1, "onion_daemon.elf");

  aniketos_notify_set_send(sceKernelSendNotificationRequest);
  aniketos_notify_set_rich_send(sceNotificationSend);
  aniketos_notify_set_toast_user([]() -> int32_t {
    int user_id = -1;
    return sceUserServiceGetForegroundUser(&user_id) == 0 ? user_id : -1;
  });

  pthread_t ipc_thread = nullptr;

  install_crash_handlers();

  sceNetCtlInit();
  sceUserServiceInitialize(&kUserServicePriority);

  LoadSettings();

  payload_args_t *args = payload_get_args();
  kernel_base = args->kdata_base_addr;

  aniketos_ready_clear(ANIKETOS_FLAG_FPS_OVERLAY);

  aniketos_proc_set_sce_hooks(
      [](int pid, char *name) -> int {
        return sceKernelGetProcessName(pid, name);
      },
      [](pid_t pid, void *info) -> int {
        return sceKernelGetAppInfo(pid, info);
      },
      []() -> int { return sceSystemServiceGetAppIdOfRunningBigApp(); });

  (void)aniketos::daemon::app_lifecycle::start();
  start_worker_threads(&ipc_thread);
  (void)aniketos::daemon::backend::start_pkg_server();
  aniketos_ready_signal_pid(ANIKETOS_READY_DAEMON, getpid());

  if (cmd_enable_toolbox())
    boot_guard_mark_running_later();

  const aniketos::Settings boot_settings = g_settings.snapshot();

  aniketos::daemon::apply_startup_destination(boot_settings);

  ipc_supervisor_loop(&ipc_thread);
}
