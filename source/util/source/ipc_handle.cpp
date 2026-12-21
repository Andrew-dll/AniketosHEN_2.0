/* Copyright (C) 2025 OnionHEN / LightningMods */

#include <aniketos/distribution.h>
#include <aniketos/notify.h>
#include <aniketos/payload.h>
#include <aniketos/proc_query.h>
#include <aniketos/settings.hpp>
#include <msg.hpp>
#include <onion_cjson.hpp>

#include "bt_audio/service.hpp"
#include "cheats/cheat_service.hpp"
#include "cheats/sync/cheat_sync_service.hpp"
#include "common_utils.h"
#include "connect/bridge.hpp"
#include "connect/http.hpp"
#include "connect_server.hpp"
#include "dump_upload.hpp"
#include "ipc.hpp"
#include "payload_center/payload_center_install.hpp"
#include "payload_center/payload_center_service.hpp"
#include "report_sender.hpp"
#include "update/launcher_service.hpp"
#include "update/update_service.hpp"
#include "util_language.h"
#include "web_tile_icon.hpp"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <limits>
#include <string>
#include <unistd.h>
#include <vector>

extern bool is_handler_enabled;
extern "C" int sceKernelGetProcessName(int pid, char *name);

void reply(int sender_socket, bool error, std::string out_var = "Nothing");

namespace {

std::atomic<uint64_t> g_cheat_request_id{1};

bool is_payload_path_identity(const std::string &id) {
  if (id.size() != ANIKETOS_PAYLOAD_IDENTITY_SIZE - 1 || id[0] != 'p')
    return false;
  for (size_t i = 1; i < id.size(); ++i) {
    const char c = id[i];
    if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f')))
      return false;
  }
  return true;
}

bool is_safe_title_id(const std::string &id) {
  if (id.empty())
    return false;
  for (char c : id) {
    if (!((c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') ||
          (c >= 'a' && c <= 'z') || c == '-' || c == '_'))
      return false;
  }
  return true;
}

bool is_version_title(const std::string &id) {
  if (id.size() != 9 || id.compare(0, 4, "NPXS") == 0)
    return false;
  for (unsigned char c : id)
    if (!std::isalnum(c))
      return false;
  return true;
}

constexpr size_t kTitleVersionPageSize = 48;

std::string game_versions_json(size_t offset) {
  static constexpr const char *kDirectories[] = {
      "/user/app",
      "/user/appmeta",
      "/user/appmeta/external",
      "/system_data/priv/appmeta",
      "/system_data/priv/appmeta/external",
      "/system_ex/app",
  };
  std::vector<std::string> titles;
  for (const char *directory : kDirectories) {
    DIR *dir = opendir(directory);
    if (!dir)
      continue;
    while (dirent *entry = readdir(dir)) {
      const std::string title = entry->d_name;
      if (is_version_title(title) &&
          std::find(titles.begin(), titles.end(), title) == titles.end())
        titles.push_back(title);
    }
    closedir(dir);
  }
  std::sort(titles.begin(), titles.end());
  const size_t begin = std::min(offset, titles.size());
  const size_t end = std::min(begin + kTitleVersionPageSize, titles.size());
  cJSON *root = cJSON_CreateObject();
  if (!root)
    return "{}";
  cJSON *versions = cJSON_AddObjectToObject(root, "versions");
  if (!versions) {
    cJSON_Delete(root);
    return "{}";
  }
  for (size_t i = begin; i < end; ++i) {
    char version[32] = {};
    if (util_resolve_game_version(titles[i].c_str(), version, sizeof(version)) ==
            0 &&
        version[0] != '\0')
      cJSON_AddStringToObject(versions, titles[i].c_str(), version);
  }
  cJSON_AddNumberToObject(root, "next",
                          end < titles.size() ? static_cast<double>(end) : -1.0);
  const std::string out = onion_cjson::print_owned(root);
  return out.empty() ? "{}" : out;
}

uint64_t parse_generation(const char *text) {
  if (!text || text[0] == '\0')
    return 0;
  uint64_t value = 0;
  for (const unsigned char *p = reinterpret_cast<const unsigned char *>(text);
       *p != '\0'; ++p) {
    if (*p < '0' || *p > '9')
      return 0;
    const uint64_t digit = *p - '0';
    if (value > (std::numeric_limits<uint64_t>::max() - digit) / 10)
      return 0;
    value = value * 10 + digit;
  }
  return value;
}

std::string make_state_json(const char *state, uint32_t task_id = 0) {
  cJSON *root = cJSON_CreateObject();
  if (!root || !cJSON_AddStringToObject(root, "state", state) ||
      !cJSON_AddNumberToObject(root, "task_id", task_id)) {
    cJSON_Delete(root);
    return {};
  }
  return onion_cjson::print_owned(root);
}

template <typename State> const char *status_state_name(State state) {
  switch (state) {
  case State::Running:
    return "running";
  case State::Ok:
    return "ok";
  case State::Error:
    return "error";
  case State::Idle:
  default:
    return "idle";
  }
}

template <typename StartResult>
const char *start_state_name(StartResult result) {
  if (result == StartResult::Started)
    return "started";
  if (result == StartResult::AlreadyRunning)
    return "already_running";
  return "rejected";
}

template <typename Service>
std::string make_cancel_state_json(const cJSON *json, Service &service) {
  const int requested_id = onion_cjson::int_item(json, "task_id", 0);
  const bool requested =
      requested_id > 0 && service.cancel(static_cast<uint32_t>(requested_id));
  return make_state_json(
      requested ? "cancel_requested" : "cancel_ignored",
      requested_id > 0 ? static_cast<uint32_t>(requested_id) : 0);
}

std::string make_payload_status_json(
    const aniketos::payload_center::Status &status) {
  cJSON *root = cJSON_CreateObject();
  if (!root ||
      !cJSON_AddNumberToObject(root, "task_id", status.task_id) ||
      !cJSON_AddStringToObject(root, "state",
                               status_state_name(status.state)) ||
      !cJSON_AddStringToObject(root, "phase", status.phase.c_str()) ||
      !cJSON_AddNumberToObject(root, "progress", status.progress) ||
      !cJSON_AddNumberToObject(root, "completed",
                               static_cast<double>(status.completed)) ||
      !cJSON_AddNumberToObject(root, "total",
                               static_cast<double>(status.total)) ||
      !cJSON_AddStringToObject(root, "error", status.error.c_str()) ||
      !cJSON_AddStringToObject(root, "item", status.item.c_str()) ||
      !cJSON_AddStringToObject(root, "identity", status.identity.c_str())) {
    cJSON_Delete(root);
    return {};
  }
  return onion_cjson::print_owned(root);
}

std::string make_update_status_json(const aniketos::update::Status &status) {
  cJSON *root = cJSON_CreateObject();
  if (!root ||
      !cJSON_AddNumberToObject(root, "task_id", status.task_id) ||
      !cJSON_AddStringToObject(root, "state",
                               status_state_name(status.state)) ||
      !cJSON_AddStringToObject(root, "phase", status.phase.c_str()) ||
      !cJSON_AddNumberToObject(root, "progress", status.progress) ||
      !cJSON_AddStringToObject(root, "error", status.error.c_str()) ||
      !cJSON_AddStringToObject(root, "version", status.version.c_str()) ||
      !cJSON_AddStringToObject(root, "installed", status.installed.c_str()) ||
      !cJSON_AddStringToObject(root, "summary", status.summary.c_str()) ||
      !cJSON_AddStringToObject(root, "channel", status.channel.c_str()) ||
      !cJSON_AddNumberToObject(root, "size",
                               static_cast<double>(status.size)) ||
      !cJSON_AddNumberToObject(root, "checked_at",
                               static_cast<double>(status.checked_at)) ||
      !cJSON_AddBoolToObject(root, "newer", status.newer) ||
      !cJSON_AddBoolToObject(root, "downloaded", status.downloaded)) {
    cJSON_Delete(root);
    return {};
  }
  return onion_cjson::print_owned(root);
}

std::string make_launcher_status_json(
    const aniketos::launcher::Status &status) {
  cJSON *root = cJSON_CreateObject();
  if (!root ||
      !cJSON_AddNumberToObject(root, "task_id", status.task_id) ||
      !cJSON_AddStringToObject(root, "state",
                               status_state_name(status.state)) ||
      !cJSON_AddStringToObject(root, "phase", status.phase.c_str()) ||
      !cJSON_AddNumberToObject(root, "progress", status.progress) ||
      !cJSON_AddStringToObject(root, "error", status.error.c_str()) ||
      !cJSON_AddStringToObject(root, "version", status.version.c_str()) ||
      !cJSON_AddStringToObject(root, "installed", status.installed.c_str()) ||
      !cJSON_AddNumberToObject(root, "size",
                               static_cast<double>(status.size)) ||
      !cJSON_AddBoolToObject(root, "youtube", status.youtube) ||
      !cJSON_AddBoolToObject(root, "supported", status.supported) ||
      !cJSON_AddBoolToObject(root, "downloaded", status.installed_flag)) {
    cJSON_Delete(root);
    return {};
  }
  return onion_cjson::print_owned(root);
}

std::string make_sync_status_json(
    const aniketos::cheats::sync::CheatSyncStatus &status) {
  cJSON *root = cJSON_CreateObject();
  const char *mirror = status.mirror == aniketos::cheats::sync::CheatMirrorId::Cnb
                           ? "cnb"
                           : "github";
  if (!root ||
      !cJSON_AddStringToObject(root, "state",
                               status_state_name(status.state)) ||
      !cJSON_AddNumberToObject(root, "task_id", status.task_id) ||
      !cJSON_AddStringToObject(root, "mirror", mirror) ||
      !cJSON_AddStringToObject(root, "catalog", status.catalog_id.c_str()) ||
      !cJSON_AddStringToObject(root, "error", status.error.c_str()) ||
      !cJSON_AddStringToObject(root, "phase", status.phase.c_str()) ||
      !cJSON_AddNumberToObject(root, "progress", status.progress_percent) ||
      !cJSON_AddNumberToObject(root, "completed",
                               static_cast<double>(status.completed)) ||
      !cJSON_AddNumberToObject(root, "total",
                               static_cast<double>(status.total))) {
    cJSON_Delete(root);
    return {};
  }
  return onion_cjson::print_owned(root);
}

}

void handleIPC(clientArgs *client, std::string &input_json,
               DaemonCommands command) {
  const int sender_socket = client->socket;

  onion_cjson::Root my_json(input_json);
  if (!my_json) {
    aniketos_notify(true, "notify.ipc.json_parse");
    reply(sender_socket, true);
    return;
  }

  switch (command) {
  case BREW_UTIL_TEST_CONNECTION:
    reply(sender_socket, false);
    break;

  case BREW_UTIL_UNUSED_LEGACY_SERVICE_SCAN:
  case BREW_UTIL_UNUSED_LEGACY_SERVICE_TOGGLE:
  case BREW_UTIL_UNUSED_KLOG:
  case BREW_UTIL_UNUSED_SHELLUI_ON_STANDBY:
  case BREW_UTIL_UNUSED_SHADOWMOUNT_TOGGLE:
  case BREW_UTIL_UNUSED_SHADOWMOUNT_STATUS:
  case BREW_UTIL_UNUSED_DPI_TOGGLE:
  case BREW_UTIL_UNUSED_DPI_STATUS:
    reply(sender_socket, true);
    break;

  case BREW_UTIL_DAEMON_PID:
    reply(sender_socket, false, std::to_string(getpid()));
    break;

  case BREW_UTIL_GET_GAME_VER: {
    const std::string title_id =
        onion_cjson::string_item(my_json.get(), "tid", "");
    if (title_id.empty()) {
      aniketos_notify(true, "notify.game.tid_failed");
      reply(sender_socket, true);
      break;
    }
    char game_version[32] = {};
    if (!is_safe_title_id(title_id) ||
        util_resolve_game_version(title_id.c_str(), game_version,
                                  sizeof(game_version)) < 0 ||
        game_version[0] == '\0') {
      aniketos_notify(true, "notify.game.version_failed");
      reply(sender_socket, true);
      break;
    }
    reply(sender_socket, false, game_version);
    break;
  }

  case BREW_UTIL_LIST_GAME_VERSIONS: {
    const int offset = onion_cjson::int_item(my_json.get(), "offset", 0);
    if (offset < 0) {
      reply(sender_socket, true);
      break;
    }
    reply(sender_socket, false,
          game_versions_json(static_cast<size_t>(offset)));
    break;
  }

  case BREW_UTIL_LAUNCH_PAYLOAD: {
    const std::string payload_path =
        onion_cjson::string_item(my_json.get(), "payload_path", "");
    const std::string title_id =
        onion_cjson::string_item(my_json.get(), "title_id", "");
    const bool loaded = is_payload_path_identity(title_id)
                            ? load_payload_with_key(payload_path.c_str(),
                                                    title_id.c_str())
                            : load_payload(payload_path.c_str());
    if (!loaded) {
      aniketos_notify(true, "notify.payload.load_failed",
                      payload_path.c_str(), title_id.c_str());
      reply(sender_socket, true);
      break;
    }
    aniketos_notify(true, "notify.payload.launched", payload_path.c_str(),
                    title_id.c_str());
    reply(sender_socket, false);
    break;
  }

  case BREW_UTIL_GET_GAME_CHEAT: {
    const std::string title_id =
        onion_cjson::string_item(my_json.get(), "tid", "");
    const int pid = onion_cjson::int_item(my_json.get(), "pid");
    const int appid = onion_cjson::int_item(my_json.get(), "appid");
    const char *mode =
        onion_cjson::string_item(my_json.get(), "mode", "browse");
    if (std::strcmp(mode, "browse") != 0 && std::strcmp(mode, "runtime") != 0) {
      reply(sender_socket, true);
      break;
    }
    char resolved_version[32] = {};
    if (!is_safe_title_id(title_id) ||
        util_resolve_game_version(title_id.c_str(), resolved_version,
                                  sizeof(resolved_version)) < 0) {
      reply(sender_socket, true);
      break;
    }
    const std::string request_id = std::to_string(
        static_cast<unsigned long long>(g_cheat_request_id.fetch_add(1)));
    const std::string shm_path = ANIKETOS_DIST_USER_DATA_ROOT "/" + title_id +
                                 "_cheats_" + request_id;

    aniketos::cheats::CheatRequest request;
    request.mode = std::strcmp(mode, "runtime") == 0
                       ? aniketos::cheats::CheatViewMode::Runtime
                       : aniketos::cheats::CheatViewMode::Browse;
    request.game = {title_id, resolved_version};
    if (request.mode == aniketos::cheats::CheatViewMode::Runtime) {
      aniketos::cheats::ProcessIdentity process;
      process.pid = pid;
      process.appid = appid;
      process.process_name =
          onion_cjson::string_item(my_json.get(), "process", "");
      if (process.process_name.empty() && process.pid > 0) {
        char name[ANIKETOS_PROC_PROCESS_NAME_LEN] = {};
        if (sceKernelGetProcessName(process.pid, name) == 0) {
          name[sizeof(name) - 1] = '\0';
          process.process_name = name;
        }
      }
      process.session_generation = parse_generation(
          onion_cjson::string_item(my_json.get(), "generation", ""));
      if (!process.valid()) {
        reply(sender_socket, true);
        break;
      }
      request.process = process;
    }

    auto &cheats = aniketos::cheats::CheatService::instance();
    cheats.ensureDir();
    if (cheats.exportList(request, shm_path) == 0) {
      reply(sender_socket, false, shm_path);
    } else {
      if (!onion_cjson::bool_item(my_json.get(), "quiet"))
        aniketos_notify(true, "notify.cheats.none", title_id.c_str(),
                        resolved_version);
      reply(sender_socket, true);
    }
    break;
  }

  case BREW_UTIL_TOGGLE_CHEAT: {
    const std::string session_id =
        onion_cjson::string_item(my_json.get(), "session_id", "");
    const std::string cheat_key =
        onion_cjson::string_item(my_json.get(), "cheat_key", "");
    const bool enabled = onion_cjson::bool_item(my_json.get(), "enabled");
    std::string status;
    auto &cheats = aniketos::cheats::CheatService::instance();
    if (cheats.toggle(session_id, cheat_key, enabled, status) == 0) {
      web::sse_broadcast("changed", "{\"domain\":\"cheats\"}");
      reply(sender_socket, false, status);
    } else {
      reply(sender_socket, true, status);
    }
    break;
  }

  case BREW_UTIL_LAUNCH_ELFLDR:
    reply(sender_socket, true);
    break;

  case BREW_UTIL_DOWNLOAD_CHEATS: {
    using aniketos::cheats::sync::CheatSyncService;
    const char *catalog =
        onion_cjson::string_item(my_json.get(), "catalog", "");
    const char *mirror =
        onion_cjson::string_item(my_json.get(), "mirror", "");
    uint32_t task_id = 0;
    const auto started = CheatSyncService::instance().start(
        g_settings.snapshot(), catalog[0] ? catalog : nullptr,
        mirror[0] ? mirror : nullptr, &task_id);
    if (started == CheatSyncService::StartResult::AlreadyRunning)
      aniketos_notify(true, "notify.cheats.sync.busy");
    const std::string body = make_state_json(start_state_name(started), task_id);
    reply(sender_socket,
          started == CheatSyncService::StartResult::Rejected || body.empty(),
          body);
    break;
  }

  case BREW_UTIL_CHEAT_SYNC_STATUS: {
    using aniketos::cheats::sync::CheatSyncService;
    const auto status = CheatSyncService::instance().status();
    const std::string body = make_sync_status_json(status);
    reply(sender_socket, body.empty(), body);
    break;
  }

  case BREW_UTIL_CANCEL_CHEAT_SYNC: {
    using aniketos::cheats::sync::CheatSyncService;
    const std::string body = make_cancel_state_json(
        my_json.get(), CheatSyncService::instance());
    reply(sender_socket, body.empty(), body);
    break;
  }

  case BREW_UTIL_PAYLOAD_CATALOG_REFRESH: {
    using Service = aniketos::payload_center::Service;
    const std::string source_id =
        onion_cjson::string_item(my_json.get(), "source_id", "");
    uint32_t task_id = 0;
    const auto started = Service::instance().refresh(source_id, &task_id);
    const std::string body = make_state_json(start_state_name(started), task_id);
    reply(sender_socket,
          started == Service::StartResult::Rejected || body.empty(), body);
    break;
  }

  case BREW_UTIL_PAYLOAD_INSTALL: {
    using Service = aniketos::payload_center::Service;
    const std::string source_id =
        onion_cjson::string_item(my_json.get(), "source_id", "");
    const std::string item_id =
        onion_cjson::string_item(my_json.get(), "item_id", "");
    const std::string url =
        onion_cjson::string_item(my_json.get(), "url", "");
    const bool replace = onion_cjson::bool_item(my_json.get(), "replace");
    uint32_t task_id = 0;
    const auto started =
        url.empty() ? Service::instance().install(source_id, item_id, replace,
                                                  &task_id)
                    : Service::instance().install_url(url, replace, &task_id);
    const std::string body = make_state_json(start_state_name(started), task_id);
    reply(sender_socket,
          started == Service::StartResult::Rejected || body.empty(), body);
    break;
  }

  case BREW_UTIL_PAYLOAD_STATUS: {
    using Service = aniketos::payload_center::Service;
    const auto status = Service::instance().status();
    const std::string body = make_payload_status_json(status);
    reply(sender_socket, body.empty(), body);
    break;
  }

  case BREW_UTIL_PAYLOAD_CANCEL: {
    using Service = aniketos::payload_center::Service;
    const std::string body =
        make_cancel_state_json(my_json.get(), Service::instance());
    reply(sender_socket, body.empty(), body);
    break;
  }

  case BREW_UTIL_PAYLOAD_REMOVE: {
    const std::string identity =
        onion_cjson::string_item(my_json.get(), "identity", "");
    const auto removed =
        aniketos::payload_center::remove_payload_by_identity(identity);
    cJSON *root = cJSON_CreateObject();
    if (!root ||
        !cJSON_AddStringToObject(root, "state", removed.ok ? "ok" : "error") ||
        !cJSON_AddStringToObject(root, "error", removed.error.c_str()) ||
        !cJSON_AddStringToObject(root, "item", identity.c_str())) {
      cJSON_Delete(root);
      reply(sender_socket, true);
      break;
    }
    const std::string body = onion_cjson::print_owned(root);
    reply(sender_socket, !removed.ok || body.empty(), body);
    break;
  }

  case BREW_UTIL_UPDATE_CHECK: {
    using Service = aniketos::update::Service;
    const std::string channel =
        onion_cjson::string_item(my_json.get(), "channel", "");
    uint32_t task_id = 0;
    const auto started = Service::instance().check(channel, false, &task_id);
    const std::string body = make_state_json(start_state_name(started), task_id);
    reply(sender_socket,
          started == Service::StartResult::Rejected || body.empty(), body);
    break;
  }

  case BREW_UTIL_UPDATE_DOWNLOAD: {
    using Service = aniketos::update::Service;
    const std::string channel =
        onion_cjson::string_item(my_json.get(), "channel", "");
    uint32_t task_id = 0;
    const auto started = Service::instance().download(channel, &task_id);
    const std::string body = make_state_json(start_state_name(started), task_id);
    reply(sender_socket,
          started == Service::StartResult::Rejected || body.empty(), body);
    break;
  }

  case BREW_UTIL_UPDATE_STATUS: {
    const auto status = aniketos::update::Service::instance().status();
    const std::string body = make_update_status_json(status);
    reply(sender_socket, body.empty(), body);
    break;
  }

  case BREW_UTIL_UPDATE_CANCEL: {
    const std::string body = make_cancel_state_json(
        my_json.get(), aniketos::update::Service::instance());
    reply(sender_socket, body.empty(), body);
    break;
  }

  case BREW_UTIL_LAUNCHER_INSTALL: {
    using Service = aniketos::launcher::Service;
    uint32_t task_id = 0;
    const auto started = Service::instance().install(&task_id);
    const std::string body = make_state_json(start_state_name(started), task_id);
    reply(sender_socket,
          started == Service::StartResult::Rejected || body.empty(), body);
    break;
  }

  case BREW_UTIL_LAUNCHER_RUN: {
    using Service = aniketos::launcher::Service;
    uint32_t task_id = 0;
    const auto started = Service::instance().run_again(&task_id);
    const std::string body = make_state_json(start_state_name(started), task_id);
    reply(sender_socket,
          started == Service::StartResult::Rejected || body.empty(), body);
    break;
  }

  case BREW_UTIL_LAUNCHER_STATUS: {
    const auto status = aniketos::launcher::Service::instance().status();
    const std::string body = make_launcher_status_json(status);
    reply(sender_socket, body.empty(), body);
    break;
  }

  case BREW_UTIL_LAUNCHER_CANCEL: {
    const std::string body = make_cancel_state_json(
        my_json.get(), aniketos::launcher::Service::instance());
    reply(sender_socket, body.empty(), body);
    break;
  }

  case BREW_UTIL_WEB_TILE_ICON:
    reply(sender_socket,
          !web_tile_icon_start(
              onion_cjson::string_item(my_json.get(), "id", ""),
              onion_cjson::string_item(my_json.get(), "url", ""),
              onion_cjson::string_item(my_json.get(), "title", "")));
    break;

  case BREW_UTIL_SEND_X5GUARD_DIAG: {
    const char *state = report_send_x5guard_diag();
    reply(sender_socket, std::strcmp(state, "failed") == 0, state);
    break;
  }

  case BREW_UTIL_SEND_DUMPS: {
    const char *state = dump_upload_start();
    reply(sender_socket, std::strcmp(state, "failed") == 0, state);
    break;
  }

  case BREW_UTIL_CONNECT_STATUS: {
    const std::string body = connect_server_status_json();
    reply(sender_socket, false, body);
    break;
  }

  case BREW_UTIL_CONNECT_DEVICES: {
    const std::string body = connect_server_devices_json();
    reply(sender_socket, body.empty(), body);
    break;
  }

  case BREW_UTIL_CONNECT_DEVICE_REVOKE: {
    const std::string id =
        onion_cjson::string_item(my_json.get(), "id", "");
    const bool revoked = connect_server_device_revoke(id);
    const std::string body = connect_server_devices_json();
    reply(sender_socket, !revoked, body);
    break;
  }

  case BREW_UTIL_CONNECT_DEVICES_REVOKE_ALL: {
    connect_server_devices_revoke_all();
    const std::string body = connect_server_devices_json();
    reply(sender_socket, false, body);
    break;
  }

  case BREW_UTIL_BT_AUDIO_STATUS: {
    const std::string body = bt_audio::status_json();
    reply(sender_socket, body.empty(), body);
    break;
  }

  case BREW_UTIL_BT_AUDIO_COMMAND: {
    const bool done = bt_audio::command(
        onion_cjson::string_item(my_json.get(), "command", ""),
        onion_cjson::string_item(my_json.get(), "argument", ""));
    const std::string body = bt_audio::status_json();
    reply(sender_socket, !done, body);
    break;
  }

  case BREW_UTIL_REMOTE_ATTACH:
    reply(sender_socket, false);
    web::bridge_serve(sender_socket);
    break;

  case BREW_UTIL_UNUSED_DOWNLOAD_KSTUFF:
    reply(sender_socket, true);
    break;

  case BREW_UTIL_UNUSED_RELOAD_CHEATS:
    reply(sender_socket, true);
    break;

  case BREW_UTIL_UNUSED_LEGACY_CMD_SERVER:
    reply(sender_socket, true);
    break;

  case BREW_KILL_DAEMON:
    is_handler_enabled = false;
    reply(sender_socket, false);
    usleep(50 * 1000);
    bt_audio::shutdown(3000);
    exit(1337);
    break;

  case BREW_UTIL_SET_SYSTEM_LANG: {
    const cJSON *lang =
        cJSON_GetObjectItemCaseSensitive(my_json.get(), "lang");
    if (lang && cJSON_IsNumber(lang)) {
      util_store_system_language(lang->valueint);
      util_apply_ui_language(g_settings.snapshot().ui_lang);
    }
    reply(sender_socket, false);
    break;
  }

  case BREW_RELOAD_SETTINGS:
    LoadSettings();
    reply(sender_socket, false);
    break;

  default:
    aniketos_notify(true, "notify.ipc.unknown_command", command);
    reply(sender_socket, true);
    break;
  }
}
