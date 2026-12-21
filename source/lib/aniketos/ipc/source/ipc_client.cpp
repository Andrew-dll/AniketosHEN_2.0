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

#include <aniketos/ipc_client.hpp>
#include <aniketos/ipc_server.hpp>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
#include <utility>

#include "onion_cjson.hpp"

namespace {

AniketosIpcNotifyFn g_notify = nullptr;

std::string json_string(const char *key, const std::string &value) {
  cJSON *object = cJSON_CreateObject();
  cJSON_AddStringToObject(object, key, value.c_str());
  return onion_cjson::print_owned(object);
}

std::string json_strings(const char *key1, const std::string &value1,
                         const char *key2, const std::string &value2) {
  cJSON *object = cJSON_CreateObject();
  cJSON_AddStringToObject(object, key1, value1.c_str());
  cJSON_AddStringToObject(object, key2, value2.c_str());
  return onion_cjson::print_owned(object);
}

std::string json_number(const char *key, double value) {
  cJSON *object = cJSON_CreateObject();
  cJSON_AddNumberToObject(object, key, value);
  return onion_cjson::print_owned(object);
}

void maybe_notify(const char *text) {
  if (g_notify) {
    g_notify(text);
  }
}

}

void aniketos_ipc_set_notify(AniketosIpcNotifyFn fn) { g_notify = fn; }

IPC_Client::IPC_Client(bool is_util_daemon, int recv_timeout_ms)
    : util_daemon(is_util_daemon), util_daemon_(is_util_daemon),
      socket_fd_(-1), recv_timeout_ms_(recv_timeout_ms) {}

IPC_Client &IPC_Client::getInstance(bool is_util_daemon) {
  constexpr int kRecvTimeoutMs = 25 * 1000;
  static IPC_Client crit(false, kRecvTimeoutMs);
  static IPC_Client util(true, kRecvTimeoutMs);
  return is_util_daemon ? util : crit;
}

const char *IPC_Client::socket_path() const {
  return util_daemon_ ? UTIL_IPC_SOC : CRIT_IPC_SOC;
}

bool IPC_Client::require_util(const char *) const { return util_daemon_; }

bool IPC_Client::require_crit(const char *) const { return !util_daemon_; }

int IPC_Client::OpenConnection(const char *path) {
  return aniketos::ipc_unix_connect(path);
}

bool IPC_Client::IPCOpenConnection() {
  if (socket_fd_ >= 0) {
    close(socket_fd_);
    socket_fd_ = -1;
  }
  socket_fd_ = OpenConnection(socket_path());
  return socket_fd_ >= 0;
}

bool IPC_Client::IPCOpenIfNotConnected() {
  if (socket_fd_ >= 0) {
    return true;
  }
  return IPCOpenConnection();
}

int IPC_Client::send_frame_unlocked(const IPCMessage &msg) {
  if (socket_fd_ < 0) {
    return -1;
  }
  return aniketos::ipc_network_send_full(socket_fd_, &msg,
                                         static_cast<int32_t>(sizeof(msg)));
}

int IPC_Client::recv_frame_unlocked(IPCMessage &msg) {
  std::memset(msg.msg, 0, sizeof(msg.msg));
  if (socket_fd_ < 0) {
    return -1;
  }

  const int timeout_ms = recv_timeout_ms_.load(std::memory_order_relaxed);
  struct timeval tv {};
  tv.tv_sec = timeout_ms / 1000;
  tv.tv_usec = (timeout_ms % 1000) * 1000;
  if (setsockopt(socket_fd_, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv)) < 0) {
    return -1;
  }

  const int received = aniketos::ipc_network_recv_full(
      socket_fd_, &msg, static_cast<int32_t>(sizeof(msg)));
  if (received < 0) {
    return received;
  }
  if (!aniketos::ipc_frame_is_complete(received)) {
    return -1;
  }
  aniketos::ipc_message_force_nul(msg);
  return received;
}

int IPC_Client::IPCReceiveData(IPCMessage &msg, std::string &ipc_msg) {
  const int received = recv_frame_unlocked(msg);
  if (received < 0) {
    IPCCloseConnection();
    return received;
  }

  const int reply_error = msg.error;
  const int failure = reply_error != 0 ? reply_error : -1;
  if (std::strlen(msg.msg) <= 2) {
    return failure;
  }

  onion_cjson::Root root(msg.msg);
  if (!root) {
    return failure;
  }

  const char *var = onion_cjson::string_item(root.get(), "var");
  if (!var) {
    return failure;
  }

  ipc_msg = var;
  return reply_error;
}

int IPC_Client::IPCSendData(const IPCMessage &msg) {
  return send_frame_unlocked(msg);
}

int IPC_Client::IPCCloseConnection() {
  if (socket_fd_ < 0) {
    return -1;
  }
  close(socket_fd_);
  socket_fd_ = -1;
  return 0;
}

bool IPC_Client::IPCSendCommand(DaemonCommands cmd, std::string &ipc_msg1,
                                std::string ipc_msg2) {
  std::lock_guard<std::mutex> lock(mu_);
  std::string json;

  if (cmd == BREW_REMOUNT_FOLDER) {
    json = json_strings("mount_src", ipc_msg1, "mount_dest", ipc_msg2);
  } else if (ipc_msg2.empty()) {
    if (cmd == BREW_DAEMON_PID || cmd == BREW_UTIL_DAEMON_PID ||
        cmd == BREW_TEST_CONNECTION || cmd == BREW_UTIL_TEST_CONNECTION) {
      json = json_number("pid", 0);
    } else {
      json = json_number("msg_1", 0);
    }
  } else {
    json = std::move(ipc_msg2);
  }

  if (!IPCOpenIfNotConnected()) {
    return false;
  }

  IPCMessage msg {};
  msg.magic = 0xDEADBABE;
  msg.cmd = cmd;
  msg.error = 0;
  std::snprintf(msg.msg, sizeof(msg.msg), "%s", json.c_str());
  aniketos::ipc_message_force_nul(msg);

  if (send_frame_unlocked(msg) < 0) {
    maybe_notify("Failed to send message to daemon");
    IPCCloseConnection();
    return false;
  }

  if (cmd == BREW_KILL_DAEMON || cmd == BREW_SHUTDOWN_STACK) {
    return true;
  }

  return IPCReceiveData(msg, ipc_msg1) == static_cast<int>(IPC_Ret::NO_ERROR);
}

int IPC_Client::GetDaemonPid() {
  std::string reply;
  if (!IPCSendCommand(util_daemon_ ? BREW_UTIL_DAEMON_PID : BREW_DAEMON_PID,
                      reply)) {
    return -1;
  }
  return std::atoi(reply.c_str());
}

IPC_Ret IPC_Client::ToggleSetting(DaemonCommands cmd, bool turn_on) {
  std::string reply;
  const std::string json = json_number("toggle", turn_on ? 1 : 0);
  if (!IPCSendCommand(cmd, reply, json)) {
    return IPC_Ret::OPERATION_FAILED;
  }
  return IPC_Ret::NO_ERROR;
}

bool IPC_Client::SetSystemLanguage(int language) {
  if (!require_util("SetSystemLanguage")) {
    return false;
  }
  std::string reply;
  return IPCSendCommand(BREW_UTIL_SET_SYSTEM_LANG, reply,
                        json_number("lang", language));
}

void IPC_Client::KillDaemon() {
  std::string reply;
  IPCSendCommand(BREW_KILL_DAEMON, reply);
}

void IPC_Client::ShutdownStack() {
  if (!require_crit("ShutdownStack")) {
    return;
  }
  std::string reply;
  IPCSendCommand(BREW_SHUTDOWN_STACK, reply);
}

void IPC_Client::ForceKillPID(int pid) {
  if (!require_crit("ForceKillPID") || pid <= 1) {
    return;
  }
  std::string reply;
  IPCSendCommand(BREW_FORCE_KILL_PID, reply, json_number("pid", pid));
}

IPC_Ret IPC_Client::CopyFile(std::string src, std::string dest) {
  if (!require_crit("CopyFile")) {
    return IPC_Ret::INVALID;
  }
  std::string reply;
  const std::string json = json_strings("path", src, "dest", dest);
  if (!IPCSendCommand(BREW_COPY_FILE, reply, json)) {
    return IPC_Ret::OPERATION_FAILED;
  }
  return IPC_Ret::NO_ERROR;
}

IPC_Ret IPC_Client::LaunchPayload(std::string payload_path, std::string tid) {
  if (!require_util("LaunchPayload")) {
    return IPC_Ret::INVALID;
  }
  std::string reply;
  const std::string json =
      json_strings("payload_path", payload_path, "title_id", tid);
  if (!IPCSendCommand(BREW_UTIL_LAUNCH_PAYLOAD, reply, json)) {
    return IPC_Ret::OPERATION_FAILED;
  }
  return IPC_Ret::NO_ERROR;
}

bool IPC_Client::GameVerFromTid(std::string tid, std::string &out_ver) {
  if (!require_util("GameVerFromTid")) {
    return false;
  }
  return IPCSendCommand(BREW_UTIL_GET_GAME_VER, out_ver,
                        json_string("tid", tid));
}

bool IPC_Client::ListGameVersions(std::string &out) {
  if (!require_util("ListGameVersions")) {
    return false;
  }
  cJSON *merged = cJSON_CreateObject();
  if (!merged) {
    return false;
  }
  int offset = 0;
  for (int page = 0; page < 4096; ++page) {
    std::string response;
    if (!IPCSendCommand(BREW_UTIL_LIST_GAME_VERSIONS, response,
                        json_number("offset", offset))) {
      cJSON_Delete(merged);
      return false;
    }
    onion_cjson::Root root(response);
    cJSON *versions =
        root ? onion_cjson::item(root.get(), "versions") : nullptr;
    if (!cJSON_IsObject(versions)) {
      cJSON_Delete(merged);
      return false;
    }
    cJSON *item = nullptr;
    cJSON_ArrayForEach(item, versions) {
      if (!item->string || !cJSON_IsString(item) || !item->valuestring)
        continue;
      cJSON *copy = cJSON_CreateString(item->valuestring);
      if (!copy || !cJSON_AddItemToObject(merged, item->string, copy)) {
        cJSON_Delete(copy);
        cJSON_Delete(merged);
        return false;
      }
    }
    const int next = onion_cjson::int_item(root.get(), "next", -1);
    if (next < 0) {
      out = onion_cjson::print_owned(merged);
      return !out.empty();
    }
    if (next <= offset) {
      cJSON_Delete(merged);
      return false;
    }
    offset = next;
  }
  cJSON_Delete(merged);
  return false;
}

bool IPC_Client::Remount(const char *src, const char *dest) {
  if (!require_crit("Remount")) {
    return false;
  }
  std::string source = src ? src : "";
  return IPCSendCommand(BREW_REMOUNT_FOLDER, source, dest ? dest : "");
}

bool IPC_Client::GetGameCheats(const std::string &tid, std::string &cheats,
                               const std::string &mode, int pid, int appid,
                               const std::string &process,
                               uint64_t generation, bool quiet) {
  if (!require_util("GetGameCheats")) {
    return false;
  }
  cJSON *request = cJSON_CreateObject();
  cJSON_AddStringToObject(request, "tid", tid.c_str());
  cJSON_AddStringToObject(request, "mode", mode.c_str());
  if (pid > 0) {
    cJSON_AddNumberToObject(request, "pid", pid);
  }
  if (appid > 0) {
    cJSON_AddNumberToObject(request, "appid", appid);
  }
  if (!process.empty()) {
    cJSON_AddStringToObject(request, "process", process.c_str());
  }
  if (generation != 0) {
    const std::string generation_text = std::to_string(generation);
    cJSON_AddStringToObject(request, "generation", generation_text.c_str());
  }
  if (quiet) {
    cJSON_AddBoolToObject(request, "quiet", true);
  }
  return IPCSendCommand(BREW_UTIL_GET_GAME_CHEAT, cheats,
                        onion_cjson::print_owned(request));
}

bool IPC_Client::ToggleGameCheat(const std::string &session_id,
                                 const std::string &cheat_key, bool enabled,
                                 std::string &cheat_status) {
  if (!require_util("ToggleGameCheat")) {
    return false;
  }
  cJSON *request = cJSON_CreateObject();
  cJSON_AddStringToObject(request, "session_id", session_id.c_str());
  cJSON_AddStringToObject(request, "cheat_key", cheat_key.c_str());
  cJSON_AddBoolToObject(request, "enabled", enabled);
  return IPCSendCommand(BREW_UTIL_TOGGLE_CHEAT, cheat_status,
                        onion_cjson::print_owned(request));
}

bool IPC_Client::DownloadCheats(const char *catalog, const char *mirror,
                                std::string &out) {
  if (!require_util("DownloadCheats")) {
    return false;
  }
  cJSON *request = cJSON_CreateObject();
  if (catalog && catalog[0]) {
    cJSON_AddStringToObject(request, "catalog", catalog);
  }
  if (mirror && mirror[0]) {
    cJSON_AddStringToObject(request, "mirror", mirror);
  }
  return IPCSendCommand(BREW_UTIL_DOWNLOAD_CHEATS, out,
                        onion_cjson::print_owned(request));
}

bool IPC_Client::CheatSyncStatus(std::string &out) {
  if (!require_util("CheatSyncStatus")) {
    return false;
  }
  return IPCSendCommand(BREW_UTIL_CHEAT_SYNC_STATUS, out, "{}");
}

bool IPC_Client::CancelCheatSync(uint32_t task_id, std::string &out) {
  if (!require_util("CancelCheatSync")) {
    return false;
  }
  return IPCSendCommand(BREW_UTIL_CANCEL_CHEAT_SYNC, out,
                        json_number("task_id", task_id));
}

void IPC_Client::Reload_Daemon_Settings() {
  std::string reply;
  IPCSendCommand(BREW_RELOAD_SETTINGS, reply);
}

bool IPC_Client::Launch_Elfldr() { return false; }

bool IPC_Client::Set_Fan_Threshold(int temp, bool enabled) {
  if (!require_crit("Set_Fan_Threshold")) {
    return false;
  }
  cJSON *request = cJSON_CreateObject();
  cJSON_AddNumberToObject(request, "speed", temp);
  cJSON_AddNumberToObject(request, "enabled", enabled ? 1 : 0);
  std::string reply;
  return IPCSendCommand(BREW_ADJUST_FAN_SPEED, reply,
                        onion_cjson::print_owned(request));
}

bool IPC_Client::EnableToolbox() {
  if (!require_crit("EnableToolbox")) {
    return false;
  }
  std::string reply;
  return IPCSendCommand(BREW_ENABLE_TOOLBOX, reply,
                        json_string("titleId", "ETAH00002"));
}

bool IPC_Client::ListPlugins(std::vector<PluginInventoryItem> &plugins) {
  if (!require_crit("ListPlugins")) {
    return false;
  }
  plugins.clear();
  int offset = 0;
  for (;;) {
    std::string response;
    if (!IPCSendCommand(BREW_PLUGIN_LIST, response,
                        json_number("offset", offset))) {
      return false;
    }

    onion_cjson::Root root(response);
    cJSON *items =
        root ? onion_cjson::item(root.get(), "plugins") : nullptr;
    if (!cJSON_IsArray(items)) {
      return false;
    }
    cJSON *item = nullptr;
    cJSON_ArrayForEach(item, items) {
      const char *plugin_id = onion_cjson::string_item(item, "id");
      const char *version = onion_cjson::string_item(item, "version");
      const char *name = onion_cjson::string_item(item, "name");
      if (!plugin_id || !version || !name) {
        return false;
      }
      plugins.push_back({plugin_id, version, name,
                         onion_cjson::bool_item(item, "running"),
                         onion_cjson::bool_item(item, "auto_start")});
    }

    const int next = onion_cjson::int_item(root.get(), "next", -1);
    if (next < 0) {
      return true;
    }
    if (next <= offset) {
      return false;
    }
    offset = next;
  }
}

bool IPC_Client::PluginOperation(DaemonCommands command,
                                 const std::string &plugin_id) {
  if (!require_crit("PluginOperation")) {
    return false;
  }
  std::string response;
  return IPCSendCommand(command, response,
                        json_string("plugin_id", plugin_id));
}

bool IPC_Client::StartPlugin(const std::string &plugin_id) {
  return PluginOperation(BREW_PLUGIN_START, plugin_id);
}

bool IPC_Client::StopPlugin(const std::string &plugin_id) {
  return PluginOperation(BREW_PLUGIN_STOP, plugin_id);
}

bool IPC_Client::ReloadPlugin(const std::string &plugin_id) {
  return PluginOperation(BREW_PLUGIN_RELOAD, plugin_id);
}

bool IPC_Client::DeletePlugin(const std::string &plugin_id) {
  return PluginOperation(BREW_PLUGIN_DELETE, plugin_id);
}

bool IPC_Client::SetPluginAutoStart(const std::string &plugin_id,
                                    bool enabled) {
  if (!require_crit("SetPluginAutoStart")) {
    return false;
  }
  cJSON *request = cJSON_CreateObject();
  cJSON_AddStringToObject(request, "plugin_id", plugin_id.c_str());
  cJSON_AddBoolToObject(request, "enabled", enabled);
  std::string response;
  return IPCSendCommand(BREW_PLUGIN_SET_AUTO_START, response,
                        onion_cjson::print_owned(request));
}

bool IPC_Client::ListSprx(std::vector<SprxInventoryItem> &sprx) {
  if (!require_crit("ListSprx")) {
    return false;
  }
  sprx.clear();
  int offset = 0;
  for (;;) {
    std::string response;
    if (!IPCSendCommand(BREW_SPRX_LIST, response,
                        json_number("offset", offset))) {
      return false;
    }

    onion_cjson::Root root(response);
    cJSON *items = root ? onion_cjson::item(root.get(), "sprx") : nullptr;
    if (!cJSON_IsArray(items)) {
      return false;
    }
    cJSON *item = nullptr;
    cJSON_ArrayForEach(item, items) {
      const char *id = onion_cjson::string_item(item, "id");
      const char *path = onion_cjson::string_item(item, "path");
      if (!id || !path) {
        return false;
      }
      SprxInventoryItem entry;
      entry.id = id;
      entry.path = path;
      entry.enabled = onion_cjson::bool_item(item, "enabled");
      entry.auto_start = onion_cjson::bool_item(item, "auto_start");
      entry.priority = onion_cjson::int_item(item, "priority", 0);
      entry.matches_current_target =
          onion_cjson::bool_item(item, "matches_current_target");
      entry.loaded_for_current_target =
          onion_cjson::bool_item(item, "loaded_for_current_target");
      cJSON *title = nullptr;
      cJSON_ArrayForEach(title, onion_cjson::item(item, "titles")) {
        if (cJSON_IsString(title)) {
          entry.titles.emplace_back(title->valuestring);
        }
      }
      cJSON_ArrayForEach(title, onion_cjson::item(item, "prefixes")) {
        if (cJSON_IsString(title)) {
          entry.prefixes.emplace_back(title->valuestring);
        }
      }
      entry.error = onion_cjson::string_item(item, "error", "");
      entry.source = onion_cjson::string_item(item, "source", "");
      sprx.push_back(std::move(entry));
    }

    const int next = onion_cjson::int_item(root.get(), "next", -1);
    if (next < 0) {
      return true;
    }
    if (next <= offset) {
      return false;
    }
    offset = next;
  }
}

bool IPC_Client::SprxOperation(DaemonCommands command, const std::string &id,
                               bool enabled) {
  if (!require_crit("SprxOperation")) {
    return false;
  }
  cJSON *request = cJSON_CreateObject();
  cJSON_AddStringToObject(request, "id", id.c_str());
  if (command == BREW_SPRX_SET_ENABLED) {
    cJSON_AddBoolToObject(request, "enabled", enabled);
  }
  std::string response;
  return IPCSendCommand(command, response,
                        onion_cjson::print_owned(request));
}

bool IPC_Client::SetSprxEnabled(const std::string &id, bool enabled) {
  return SprxOperation(BREW_SPRX_SET_ENABLED, id, enabled);
}

bool IPC_Client::DeleteSprx(const std::string &id) {
  return SprxOperation(BREW_SPRX_DELETE, id);
}
