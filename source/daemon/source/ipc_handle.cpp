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

#include "daemon_ops.hpp"
#include <aniketos/platform.h>
#include <aniketos/settings.hpp>
#include "onion_cjson.hpp"
#include "globalconf.hpp"
#include "plugin_manager_runtime.hpp"
#include "sprx_plugin_manager_runtime.hpp"
#include "kbm_service.hpp"
#include "daemon_mounts.hpp"
#include "daemon_services.hpp"
#include <msg.hpp>
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include <errno.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <unistd.h>

bool copyRecursive(const char *source, const char *destination);
bool copyFile(const char *source, const char *destination);
uint64_t calculateTotalSize(const char *path);
extern "C" int unmount(const char *path, int flags);

namespace {

constexpr size_t kPluginInventoryPageSize = 8;
constexpr size_t kSprxFrameMargin = 256;
constexpr int kUnmountAttempts = 20;

std::string plugin_inventory_page(size_t offset) {
  const std::vector<aniketos::plugin::InventoryEntry> inventory =
      aniketos::daemon::plugins::inventory();
  const size_t begin = std::min(offset, inventory.size());
  const size_t end = std::min(begin + kPluginInventoryPageSize, inventory.size());

  cJSON *root = cJSON_CreateObject();
  cJSON *items = cJSON_CreateArray();
  cJSON_AddItemToObject(root, "plugins", items);
  for (size_t index = begin; index < end; ++index) {
    const aniketos::plugin::InventoryEntry &entry = inventory[index];
    cJSON *item = cJSON_CreateObject();
    cJSON_AddStringToObject(item, "id", entry.descriptor.plugin_id.c_str());
    cJSON_AddStringToObject(item, "version", entry.descriptor.version.c_str());
    cJSON_AddStringToObject(item, "name", entry.descriptor.name.c_str());
    cJSON_AddBoolToObject(item, "running", entry.running());
    cJSON_AddBoolToObject(item, "auto_start", entry.auto_start());
    cJSON_AddItemToArray(items, item);
  }
  cJSON_AddNumberToObject(root, "next",
                          end < inventory.size() ? static_cast<double>(end)
                                                 : -1.0);
  return onion_cjson::print_owned(root);
}

cJSON *sprx_inventory_item(const aniketos::sprx::SprxInventoryEntry &entry) {
  cJSON *item = cJSON_CreateObject();
  cJSON_AddStringToObject(item, "id", entry.id.c_str());
  cJSON_AddStringToObject(item, "path", entry.path.c_str());
  cJSON_AddBoolToObject(item, "enabled", entry.enabled);
  cJSON_AddBoolToObject(item, "auto_start", entry.auto_start);
  cJSON_AddNumberToObject(item, "priority", entry.priority);
  cJSON_AddBoolToObject(item, "matches_current_target",
                        entry.matches_current_target);
  cJSON_AddBoolToObject(item, "loaded_for_current_target",
                        entry.loaded_for_current_target);
  cJSON_AddStringToObject(item, "source", entry.source.c_str());
  cJSON *titles = cJSON_AddArrayToObject(item, "titles");
  for (const std::string &title : entry.exact_title_ids)
    cJSON_AddItemToArray(titles, cJSON_CreateString(title.c_str()));
  cJSON *prefixes = cJSON_AddArrayToObject(item, "prefixes");
  for (const std::string &prefix : entry.title_id_prefixes)
    cJSON_AddItemToArray(prefixes, cJSON_CreateString(prefix.c_str()));
  if (!entry.last_error.empty())
    cJSON_AddStringToObject(item, "error", entry.last_error.c_str());
  return item;
}

std::string sprx_inventory_page(size_t offset) {
  const std::vector<aniketos::sprx::SprxInventoryEntry> inventory =
      aniketos::daemon::sprx_plugins::inventory();
  const size_t begin = std::min(offset, inventory.size());
  cJSON *root = cJSON_CreateObject();
  cJSON *items = cJSON_CreateArray();
  cJSON_AddItemToObject(root, "sprx", items);
  size_t end = begin;
  while (end < inventory.size()) {
    cJSON_AddItemToArray(items, sprx_inventory_item(inventory[end]));
    const std::string page = onion_cjson::print_owned(cJSON_Duplicate(root, 1));
    if (aniketos::ipc_json_escape(page).size() + kSprxFrameMargin <
        DAEMON_BUFF_MAX) {
      ++end;
      continue;
    }
    if (end == begin) {
      ++end;
      break;
    }
    cJSON_DeleteItemFromArray(items, cJSON_GetArraySize(items) - 1);
    break;
  }
  cJSON_AddNumberToObject(root, "next",
                          end < inventory.size() ? static_cast<double>(end)
                                                 : -1.0);
  return onion_cjson::print_owned(root);
}

const char *required_string(const cJSON *request, const char *key) {
  const char *value = onion_cjson::string_item(request, key);
  return value != nullptr && *value != '\0' ? value : nullptr;
}

template <typename Result>
void reply_operation(int sender_socket, const Result &result) {
  reply(sender_socket, !result.success,
        result.success ? std::string("ok") : result.error);
}

void handle_plugin_list(int sender_socket, const cJSON *request) {
  const int offset = onion_cjson::int_item(request, "offset", 0);
  if (offset < 0) {
    reply(sender_socket, true, "invalid plugin inventory offset");
    return;
  }
  const std::string page = plugin_inventory_page(static_cast<size_t>(offset));
  if (aniketos::ipc_json_escape(page).size() >= DAEMON_BUFF_MAX) {
    reply(sender_socket, true, "plugin inventory page exceeds IPC frame");
    return;
  }
  reply(sender_socket, false, page);
}

void handle_sprx_list(int sender_socket, const cJSON *request) {
  const int offset = onion_cjson::int_item(request, "offset", 0);
  if (offset < 0) {
    reply(sender_socket, true, "invalid SPRX inventory offset");
    return;
  }
  const std::string page = sprx_inventory_page(static_cast<size_t>(offset));
  if (aniketos::ipc_json_escape(page).size() >= DAEMON_BUFF_MAX) {
    reply(sender_socket, true, "SPRX inventory page exceeds IPC frame");
    return;
  }
  reply(sender_socket, false, page);
}

aniketos::plugin::OperationResult
run_plugin_operation(DaemonCommands command, const char *plugin_id) {
  if (command == BREW_PLUGIN_START)
    return aniketos::daemon::plugins::start_plugin(plugin_id);
  if (command == BREW_PLUGIN_STOP)
    return aniketos::daemon::plugins::stop_plugin(plugin_id);
  if (command == BREW_PLUGIN_RELOAD)
    return aniketos::daemon::plugins::reload_plugin(plugin_id);
  return aniketos::daemon::plugins::remove_plugin(plugin_id);
}

void handle_plugin_action(int sender_socket, const cJSON *request,
                          DaemonCommands command) {
  const char *plugin_id = required_string(request, "plugin_id");
  if (!plugin_id) {
    reply(sender_socket, true, "missing plugin_id");
    return;
  }
  const aniketos::plugin::OperationResult result =
      run_plugin_operation(command, plugin_id);
  reply_operation(sender_socket, result);
}

void handle_plugin_auto_start(int sender_socket, const cJSON *request) {
  const char *plugin_id = required_string(request, "plugin_id");
  if (!plugin_id) {
    reply(sender_socket, true, "missing plugin_id");
    return;
  }
  const aniketos::plugin::OperationResult result =
      aniketos::daemon::plugins::set_auto_start(
          plugin_id, onion_cjson::bool_item(request, "enabled"));
  reply_operation(sender_socket, result);
}

void handle_sprx_action(int sender_socket, const cJSON *request,
                        DaemonCommands command) {
  const char *id = required_string(request, "id");
  if (!id) {
    reply(sender_socket, true, "missing SPRX id");
    return;
  }
  aniketos::sprx::SprxOperationResult result;
  if (command == BREW_SPRX_SET_ENABLED) {
    result = aniketos::daemon::sprx_plugins::set_enabled(
        id, onion_cjson::bool_item(request, "enabled"));
  } else {
    result = aniketos::daemon::sprx_plugins::remove(id);
  }
  reply_operation(sender_socket, result);
}

void handle_remount_folder(int sender_socket, const cJSON *request) {
  const std::string dest_path =
      onion_cjson::string_item(request, "mount_dest", "");
  const std::string src_path =
      onion_cjson::string_item(request, "mount_src", "");
  const std::string param_json_path = dest_path + "/sce_sys/param.json";

  if (dest_path.rfind("/user") == std::string::npos &&
      dest_path.length() <= std::strlen("/system_ex/app/")) {
    aniketos_notify(true, "notify.ipc.invalid_path", dest_path.length());
    reply(sender_socket, true);
    return;
  }

  (void)mkdir(dest_path.c_str(), 0777);

  if (if_exists(param_json_path.c_str())) {
    bool unmounted = false;
    for (int attempt = 0; attempt < kUnmountAttempts; ++attempt) {
      if (unmount(dest_path.c_str(), MNT_FORCE) == 0) {
        unmounted = true;
        break;
      }
    }
    if (!unmounted) {
      aniketos_notify(true, "notify.fs.unmount", std::strerror(errno));
      reply(sender_socket, true);
      return;
    }
  }

  if (!remount(src_path.c_str(), dest_path.c_str(), MNT_FORCE)) {
    if (errno == EBADF || errno == EPERM || errno == EIO) {
      (void)unmount(dest_path.c_str(), MNT_FORCE);
    }
    if (!remount(src_path.c_str(), dest_path.c_str(), MNT_UPDATE)) {
      aniketos_notify(true, "notify.fs.remount", std::strerror(errno),
                      src_path.c_str());
      reply(sender_socket, true);
      return;
    }
  }

  reply(sender_socket, false);
}

void handle_fan_speed(int sender_socket, const cJSON *request) {
  const int speed = onion_cjson::int_item(request, "speed");
  const int enabled = onion_cjson::int_item(request, "enabled");
  if (speed < aniketos::kFanThresholdMinCelsius ||
      speed > aniketos::kFanThresholdMaxCelsius) {
    aniketos_notify(true, "notify.fan.invalid_speed", speed);
    reply(sender_socket, true);
    return;
  }

  if (!enabled) {
    const aniketos::Settings previous = g_settings.snapshot();
    const bool restored = restore_automatic_fan();
    const aniketos::Settings updated =
        g_settings.update([](aniketos::Settings &settings) {
          settings.enable_fan_speed = false;
        });
    if (!restored || !aniketos::settings_save(updated)) {
      g_settings.store(previous);
      if (previous.enable_fan_speed)
        (void)set_fan_threshold(previous.fan_threshold);
      else
        (void)restore_automatic_fan();
      reply(sender_socket, true);
      return;
    }
    SettingsNoteDiskWritten();
    reply(sender_socket, false);
    return;
  }

  if (set_fan_threshold(speed)) {
    const aniketos::Settings previous = g_settings.snapshot();
    const aniketos::Settings updated =
        g_settings.update([speed](aniketos::Settings &settings) {
          settings.enable_fan_speed = true;
          settings.fan_threshold = speed;
        });
    if (!aniketos::settings_save(updated)) {
      g_settings.store(previous);
      if (previous.enable_fan_speed)
        (void)set_fan_threshold(previous.fan_threshold);
      else
        (void)restore_automatic_fan();
      aniketos_notify(true, "notify.fan.adjust_failed");
      reply(sender_socket, true);
      return;
    }
    SettingsNoteDiskWritten();
    reply(sender_socket, false);
    return;
  }

  aniketos_notify(true, "notify.fan.adjust_failed");
  reply(sender_socket, true);
}

void handle_system_toggle(int sender_socket, const cJSON *request) {
  const char *key = required_string(request, "key");
  if (!key) {
    reply(sender_socket, true, "missing setting key");
    return;
  }
  const bool enabled = onion_cjson::bool_item(request, "enabled");
  std::string message;
  const bool changed =
      std::strcmp(key, "mounts.external") == 0
          ? set_mount_external(enabled, message)
          : set_service_by_key(key, enabled, message);
  reply(sender_socket, !changed, message);
}

}

void handleIPC(clientArgs *client, std::string &input,
               DaemonCommands command) {
  const int sender_socket = client->socket;

  onion_cjson::Root request_json(input);
  if (!request_json) {
    aniketos_notify(true, "notify.ipc.json_parse");
    reply(sender_socket, true);
    return;
  }

  const cJSON *request = request_json.get();
  switch (command) {
  case BREW_TEST_CONNECTION:
    reply(sender_socket, false);
    break;
  case BREW_PLUGIN_LIST:
    handle_plugin_list(sender_socket, request);
    break;
  case BREW_SPRX_LIST:
    handle_sprx_list(sender_socket, request);
    break;
  case BREW_PLUGIN_START:
  case BREW_PLUGIN_STOP:
  case BREW_PLUGIN_RELOAD:
  case BREW_PLUGIN_DELETE:
    handle_plugin_action(sender_socket, request, command);
    break;
  case BREW_PLUGIN_SET_AUTO_START:
    handle_plugin_auto_start(sender_socket, request);
    break;
  case BREW_SPRX_SET_ENABLED:
  case BREW_SPRX_DELETE:
    handle_sprx_action(sender_socket, request, command);
    break;
  case BREW_ENABLE_TOOLBOX:
    reply(sender_socket, !cmd_enable_toolbox());
    break;
  case BREW_LAST_RET: {
    const bool failed = daemon_last_ipc_error() != 0;
    reply(sender_socket, failed, failed ? "1" : "0");
    break;
  }
  case BREW_UNUSED_ACTIVATE_DUMPER:
  case BREW_UNUSED_DECRYPT_DIR:
  case BREW_UNUSED_TESTKIT_CHECK:
    reply(sender_socket, true);
    break;
  case BREW_UNUSED_1:
    aniketos_notify(true, "notify.ipc.unused");
    reply(sender_socket, true);
    break;
  case BREW_REMOUNT_FOLDER:
    handle_remount_folder(sender_socket, request);
    break;
  case BREW_STAT_CMD: {
    const char *path = onion_cjson::string_item(request, "path");
    if (!path || !*path) {
      reply(sender_socket, true);
      break;
    }
    struct stat file_stat;
    if (stat(path, &file_stat) != 0) {
      reply(sender_socket, true);
      break;
    }
    char size_text[64];
    snprintf(size_text, sizeof(size_text), "%ld",
             static_cast<long>(file_stat.st_size));
    reply(sender_socket, false, size_text);
    break;
  }
  case BREW_CALC_DIR_SIZE: {
    const char *path = onion_cjson::string_item(request, "path");
    if (!path || !*path) {
      reply(sender_socket, true);
      break;
    }
    const uint64_t size = calculateTotalSize(path);
    char size_text[64];
    snprintf(size_text, sizeof(size_text), "%lu",
             static_cast<unsigned long>(size));
    reply(sender_socket, false, size_text);
    break;
  }
  case BREW_COPY_FILE: {
    const char *path = onion_cjson::string_item(request, "path");
    const char *dest = onion_cjson::string_item(request, "dest");
    if (!path || !*path || !dest || !*dest) {
      reply(sender_socket, true);
      break;
    }
    reply(sender_socket, !copyFile(path, dest));
    break;
  }
  case BREW_COPY_DIR: {
    const char *path = onion_cjson::string_item(request, "path");
    const char *dest = onion_cjson::string_item(request, "dest");
    if (!path || !*path || !dest || !*dest) {
      reply(sender_socket, true);
      break;
    }
    char size_text[64];
    snprintf(size_text, sizeof(size_text), "%lu",
             static_cast<unsigned long>(calculateTotalSize(path)));
    if (!copyRecursive(path, dest)) {
      reply(sender_socket, true);
      break;
    }
    reply(sender_socket, false, size_text);
    break;
  }
  case BREW_DELETE_DIR: {
    const char *path = onion_cjson::string_item(request, "path");
    if (!path || !*path) {
      reply(sender_socket, true);
      break;
    }
    reply(sender_socket, !rmtree(path));
    break;
  }
  case BREW_TEST_SB_FILE: {
    const char *path = onion_cjson::string_item(request, "path");
    if (!path || !*path) {
      reply(sender_socket, true);
      break;
    }
    reply(sender_socket, !test_sb_file(path));
    break;
  }
  case BREW_DAEMON_PID: {
    char pid_text[32];
    snprintf(pid_text, sizeof(pid_text), "%d", getpid());
    reply(sender_socket, false, pid_text);
    break;
  }
  case BREW_ADJUST_FAN_SPEED:
    handle_fan_speed(sender_socket, request);
    break;
  case BREW_KILL_DAEMON:
    is_handler_enabled = false;
    g_stack_shutting_down.store(true, std::memory_order_release);
    shutdown_services();
    (void)unmount_sandboxes();
    reply(sender_socket, false);
    usleep(50 * 1000);
    exit(1337);
  case BREW_SHUTDOWN_STACK:
    reply(sender_socket, false, "shutting down");
    usleep(100 * 1000);
    cmd_shutdown_aniketos_stack();
  case BREW_RESTART_SHELLUI:
    reply(sender_socket, false);
    usleep(100 * 1000);
    cmd_restart_shellui();
    break;
  case BREW_FORCE_KILL_PID: {
    const int pid = onion_cjson::int_item(request, "pid");
    if (pid <= 1) {
      reply(sender_socket, true);
      break;
    }
    ForceKillProc(pid);
    reply(sender_socket, false);
    break;
  }
  case BREW_KBM_RELOAD:
    aniketos::daemon::kbm::request_reload();
    reply(sender_socket, false);
    break;
  case BREW_SET_SYSTEM_TOGGLE:
    handle_system_toggle(sender_socket, request);
    break;
  case BREW_RELOAD_SETTINGS: {
    const bool ok = LoadSettings(true);
    if (ok)
      aniketos_notify(true, "notify.settings.reloaded");
    reply(sender_socket, !ok);
    break;
  }
  case BREW_CHMOD_DIR: {
    const char *path = onion_cjson::string_item(request, "path");
    if (!path || !*path) {
      reply(sender_socket, true);
      break;
    }
    const int result = change_permissions_recursive(path);
    reply(sender_socket, result != 0);
    break;
  }
  default:
    aniketos_notify(true, "notify.ipc.unknown_command", command);
    reply(sender_socket, true);
    break;
  }
}
