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

#include <mutex>
#include <string>

#include "onion_cjson.hpp"

namespace {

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

std::string json_string_bool(const char *key, const std::string &value,
                             const char *bool_key, bool bool_value) {
  cJSON *object = cJSON_CreateObject();
  cJSON_AddStringToObject(object, key, value.c_str());
  cJSON_AddBoolToObject(object, bool_key, bool_value);
  return onion_cjson::print_owned(object);
}

std::string json_strings_bool(const char *key1, const std::string &value1,
                              const char *key2, const std::string &value2,
                              const char *bool_key, bool bool_value) {
  cJSON *object = cJSON_CreateObject();
  cJSON_AddStringToObject(object, key1, value1.c_str());
  cJSON_AddStringToObject(object, key2, value2.c_str());
  cJSON_AddBoolToObject(object, bool_key, bool_value);
  return onion_cjson::print_owned(object);
}

std::string json_number(const char *key, double value) {
  cJSON *object = cJSON_CreateObject();
  cJSON_AddNumberToObject(object, key, value);
  return onion_cjson::print_owned(object);
}

}

bool IPC_Client::IsAvailable() {
  std::lock_guard<std::mutex> lock(mu_);
  return IPCOpenIfNotConnected();
}

bool IPC_Client::RestartShellUI() {
  if (!require_crit("RestartShellUI")) {
    return false;
  }
  std::string reply;
  return IPCSendCommand(BREW_RESTART_SHELLUI, reply);
}

bool IPC_Client::WebTileIcon(const std::string &id, const std::string &url,
                             const std::string &title) {
  if (!require_util("WebTileIcon")) {
    return false;
  }
  cJSON *request = cJSON_CreateObject();
  cJSON_AddStringToObject(request, "id", id.c_str());
  cJSON_AddStringToObject(request, "url", url.c_str());
  cJSON_AddStringToObject(request, "title", title.c_str());
  std::string response;
  return IPCSendCommand(BREW_UTIL_WEB_TILE_ICON, response,
                        onion_cjson::print_owned(request));
}

bool IPC_Client::RefreshPayloadCatalog(const std::string &source_id,
                                       std::string &out) {
  if (!require_util("RefreshPayloadCatalog")) {
    return false;
  }
  return IPCSendCommand(BREW_UTIL_PAYLOAD_CATALOG_REFRESH, out,
                        json_string("source_id", source_id));
}

bool IPC_Client::InstallPayload(const std::string &source_id,
                                const std::string &item_id, bool replace,
                                std::string &out) {
  if (!require_util("InstallPayload")) {
    return false;
  }
  return IPCSendCommand(
      BREW_UTIL_PAYLOAD_INSTALL, out,
      json_strings_bool("source_id", source_id, "item_id", item_id, "replace",
                        replace));
}

bool IPC_Client::InstallPayloadFromUrl(const std::string &url, bool replace,
                                       std::string &out) {
  if (!require_util("InstallPayloadFromUrl")) {
    return false;
  }
  return IPCSendCommand(BREW_UTIL_PAYLOAD_INSTALL, out,
                        json_string_bool("url", url, "replace", replace));
}

bool IPC_Client::PayloadInstallStatus(std::string &out) {
  if (!require_util("PayloadInstallStatus")) {
    return false;
  }
  return IPCSendCommand(BREW_UTIL_PAYLOAD_STATUS, out, "{}");
}

bool IPC_Client::ConnectStatus(std::string &out) {
  if (!require_util("ConnectStatus")) {
    return false;
  }
  return IPCSendCommand(BREW_UTIL_CONNECT_STATUS, out, "{}");
}

bool IPC_Client::ConnectDevices(std::string &out) {
  if (!require_util("ConnectDevices")) {
    return false;
  }
  return IPCSendCommand(BREW_UTIL_CONNECT_DEVICES, out, "{}");
}

bool IPC_Client::BtAudioStatus(std::string &out) {
  if (!require_util("BtAudioStatus")) {
    return false;
  }
  return IPCSendCommand(BREW_UTIL_BT_AUDIO_STATUS, out, "{}");
}

bool IPC_Client::BtAudioCommand(const std::string &command,
                                const std::string &argument, std::string &out) {
  if (!require_util("BtAudioCommand")) {
    return false;
  }
  return IPCSendCommand(BREW_UTIL_BT_AUDIO_COMMAND, out,
                        json_strings("command", command, "argument", argument));
}

bool IPC_Client::ConnectDeviceRevoke(const std::string &id,
                                     std::string &out) {
  if (!require_util("ConnectDeviceRevoke")) {
    return false;
  }
  return IPCSendCommand(BREW_UTIL_CONNECT_DEVICE_REVOKE, out,
                        json_string("id", id));
}

bool IPC_Client::ConnectDevicesRevokeAll(std::string &out) {
  if (!require_util("ConnectDevicesRevokeAll")) {
    return false;
  }
  return IPCSendCommand(BREW_UTIL_CONNECT_DEVICES_REVOKE_ALL, out, "{}");
}

bool IPC_Client::CancelPayloadInstall(uint32_t task_id, std::string &out) {
  if (!require_util("CancelPayloadInstall")) {
    return false;
  }
  return IPCSendCommand(BREW_UTIL_PAYLOAD_CANCEL, out,
                        json_number("task_id", task_id));
}

bool IPC_Client::RemovePayload(const std::string &identity,
                               std::string &out) {
  if (!require_util("RemovePayload")) {
    return false;
  }
  return IPCSendCommand(BREW_UTIL_PAYLOAD_REMOVE, out,
                        json_string("identity", identity));
}

bool IPC_Client::UpdateCheck(const std::string &channel, std::string &out) {
  if (!require_util("UpdateCheck")) {
    return false;
  }
  return IPCSendCommand(BREW_UTIL_UPDATE_CHECK, out,
                        json_string("channel", channel));
}

bool IPC_Client::UpdateDownload(const std::string &channel, std::string &out) {
  if (!require_util("UpdateDownload")) {
    return false;
  }
  return IPCSendCommand(BREW_UTIL_UPDATE_DOWNLOAD, out,
                        json_string("channel", channel));
}

bool IPC_Client::UpdateStatus(std::string &out) {
  if (!require_util("UpdateStatus")) {
    return false;
  }
  return IPCSendCommand(BREW_UTIL_UPDATE_STATUS, out, "{}");
}

bool IPC_Client::UpdateCancel(uint32_t task_id, std::string &out) {
  if (!require_util("UpdateCancel")) {
    return false;
  }
  return IPCSendCommand(BREW_UTIL_UPDATE_CANCEL, out,
                        json_number("task_id", task_id));
}

bool IPC_Client::LauncherInstall(std::string &out) {
  if (!require_util("LauncherInstall")) {
    return false;
  }
  return IPCSendCommand(BREW_UTIL_LAUNCHER_INSTALL, out, "{}");
}

bool IPC_Client::LauncherRun(std::string &out) {
  if (!require_util("LauncherRun")) {
    return false;
  }
  return IPCSendCommand(BREW_UTIL_LAUNCHER_RUN, out, "{}");
}

bool IPC_Client::LauncherStatus(std::string &out) {
  if (!require_util("LauncherStatus")) {
    return false;
  }
  return IPCSendCommand(BREW_UTIL_LAUNCHER_STATUS, out, "{}");
}

bool IPC_Client::LauncherCancel(uint32_t task_id, std::string &out) {
  if (!require_util("LauncherCancel")) {
    return false;
  }
  return IPCSendCommand(BREW_UTIL_LAUNCHER_CANCEL, out,
                        json_number("task_id", task_id));
}

bool IPC_Client::SetSystemToggle(const std::string &key, bool enabled,
                                 std::string &out) {
  if (!require_crit("SetSystemToggle")) {
    return false;
  }
  return IPCSendCommand(BREW_SET_SYSTEM_TOGGLE, out,
                        json_string_bool("key", key, "enabled", enabled));
}
