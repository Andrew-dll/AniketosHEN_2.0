#include "api_common.hpp"
#include "cheats/cheat_service.hpp"
#include "cheats/sync/cheat_sync_service.hpp"
#include "common_utils.h"
#include "connect/api.hpp"
#include "connect/bridge.hpp"
#include "remote_apps.hpp"
#include "remote_cheats.hpp"
#include "util_platform.h"

#include <cstdint>
#include <cstdlib>
#include <ctime>
#include <dirent.h>
#include <mutex>
#include <string>
#include <sys/stat.h>
#include <vector>

namespace web::api {
namespace {

struct Folder {
  std::mutex mutex;
  bool scanned = false;
  time_t mtime_seconds = 0;
  long mtime_nanoseconds = 0;
  remote_cheats::Index index;
};

Folder folder;

remote_cheats::Index cheat_index() {
  struct stat info {};
  std::lock_guard<std::mutex> lock(folder.mutex);
  if (stat(ANIKETOS_CHEATS_DIR, &info) != 0 || !S_ISDIR(info.st_mode)) {
    folder.scanned = false;
    folder.index.clear();
    return {};
  }
  if (folder.scanned && folder.mtime_seconds == info.st_mtim.tv_sec &&
      folder.mtime_nanoseconds == info.st_mtim.tv_nsec) {
    return folder.index;
  }
  std::vector<std::string> names;
  DIR *dir = opendir(ANIKETOS_CHEATS_DIR);
  if (!dir) {
    folder.scanned = false;
    folder.index.clear();
    return {};
  }
  while (const dirent *entry = readdir(dir))
    names.emplace_back(entry->d_name);
  closedir(dir);
  folder.index = remote_cheats::index(names);
  folder.mtime_seconds = info.st_mtim.tv_sec;
  folder.mtime_nanoseconds = info.st_mtim.tv_nsec;
  folder.scanned = true;
  return folder.index;
}

std::string installed_version(const std::string &id) {
  char version[32] = {};
  return util_resolve_game_version(id.c_str(), version, sizeof(version)) == 0
             ? version
             : "";
}

cJSON *json_strings(const std::vector<std::string> &values) {
  cJSON *array = cJSON_CreateArray();
  for (const std::string &value : values)
    cJSON_AddItemToArray(array, cJSON_CreateString(value.c_str()));
  return array;
}

void add_nullable_string(cJSON *object, const char *key,
                         const std::string &value) {
  if (value.empty())
    cJSON_AddNullToObject(object, key);
  else
    cJSON_AddStringToObject(object, key, value.c_str());
}

bool read_title_id(const Request &req, Response &res, std::string *id) {
  const auto found = req.params.find("title_id");
  if (found == req.params.end() ||
      !remote_apps::valid_title_id(found->second)) {
    fail(res, 400, "invalid_id",
         "Not a title id (4 capital letters and 5 digits).");
    return false;
  }
  *id = found->second;
  return true;
}

void list_games(Request &, Response &res) {
  const remote_cheats::Index index = cheat_index();
  const std::string running = running_title();
  cJSON *data = cJSON_CreateObject();
  cJSON *items = cJSON_AddArrayToObject(data, "items");
  cJSON *running_item = nullptr;
  for (const auto &[id, meta] : installed_titles()) {
    const auto found = index.find(id);
    if (found == index.end())
      continue;
    const std::string installed = installed_version(id);
    cJSON *game = cJSON_CreateObject();
    cJSON_AddStringToObject(game, "title_id", id.c_str());
    cJSON_AddStringToObject(
        game, "name", meta.title.empty() ? id.c_str() : meta.title.c_str());
    cJSON_AddStringToObject(game, "platform", meta.platform.c_str());
    cJSON_AddStringToObject(game, "icon",
                            ("/api/v1/apps/" + id + "/icon").c_str());
    add_nullable_string(game, "version", installed);
    cJSON_AddItemToObject(game, "versions",
                          json_strings(found->second.versions));
    cJSON_AddBoolToObject(
        game, "match",
        remote_cheats::has_version(found->second,
                                   remote_cheats::version_token(installed)));
    cJSON_AddNumberToObject(game, "files", found->second.files);
    cJSON_AddBoolToObject(game, "running", id == running);
    if (id == running)
      running_item = game;
    else
      cJSON_AddItemToArray(items, game);
  }
  if (running_item)
    cJSON_InsertItemInArray(items, 0, running_item);
  add_nullable_string(data, "running", running);
  cJSON *collection = cJSON_AddObjectToObject(data, "collection");
  int file_count = 0;
  for (const auto &entry : index)
    file_count += entry.second.files;
  cJSON_AddNumberToObject(collection, "titles",
                          static_cast<double>(index.size()));
  cJSON_AddNumberToObject(collection, "files", file_count);
  ok(res, data);
}

bool running_process(aniketos::cheats::ProcessIdentity &out,
                     std::string &title_id, std::string &why) {
  std::string reply;
  if (!bridge_call("apps.process", "{}", reply, 3000)) {
    why = reply == "not_running" || reply == "no_process" ? reply
                                                          : "shellui_unavailable";
    return false;
  }
  Json root = json(onion_cjson::parse_exact(reply.data(), reply.size()));
  title_id = onion_cjson::string_item(root.get(), "title_id", "");
  out.pid = onion_cjson::int_item(root.get(), "pid", 0);
  out.appid = onion_cjson::int_item(root.get(), "app_id", 0);
  out.process_name = onion_cjson::string_item(root.get(), "process", "");
  out.session_generation = std::strtoull(
      onion_cjson::string_item(root.get(), "generation", "0"), nullptr, 10);
  if (!out.valid()) {
    why = "no_process";
    return false;
  }
  return true;
}

void get_game(Request &req, Response &res) {
  std::string id;
  if (!read_title_id(req, res, &id))
    return;
  const remote_cheats::Index index = cheat_index();
  const auto found = index.find(id);
  if (found == index.end()) {
    fail(res, 404, "not_found",
         "There are no cheats for this game on the PS5.");
    return;
  }
  const auto query = req.query.find("version");
  const std::string installed = installed_version(id);
  const std::string token = remote_cheats::version_token(installed);
  const std::string shown =
      remote_cheats::pick(found->second,
                          query == req.query.end() ? "" : query->second, token);

  aniketos::cheats::CheatRequest request;
  request.game = {id, shown};
  std::string reason;
  std::string running_id;
  aniketos::cheats::ProcessIdentity process;
  const bool have = running_process(process, running_id, reason);
  const bool running = have && running_id == id;
  if (have && !running)
    reason = "not_running";
  else if (running && (token.empty() || shown != token))
    reason = "other_version";
  else if (running) {
    request.mode = aniketos::cheats::CheatViewMode::Runtime;
    request.game.version = installed;
    request.process = process;
  }

  auto &service = aniketos::cheats::CheatService::instance();
  service.ensureDir();
  std::string list;
  if (service.exportListJson(request, list) < 0 &&
      request.mode == aniketos::cheats::CheatViewMode::Runtime) {
    reason = "no_match";
    request.mode = aniketos::cheats::CheatViewMode::Browse;
    request.game.version = shown;
    request.process.reset();
    service.exportListJson(request, list);
  }
  int count = 0;
  cJSON *groups = list.empty() ? nullptr : remote_cheats::groups(list, &count);
  if (!groups) {
    fail(res, 422, "failed", "The cheat files of this game could not be read.");
    return;
  }
  const bool live =
      request.mode == aniketos::cheats::CheatViewMode::Runtime;
  onion_cjson::Root root(list);
  remote_apps::Meta meta;
  const bool is_installed = title_meta(id, &meta);
  const char *file_name = onion_cjson::string_item(root.get(), "name", "");

  cJSON *data = cJSON_CreateObject();
  cJSON_AddStringToObject(data, "title_id", id.c_str());
  cJSON_AddStringToObject(
      data, "name",
      is_installed && !meta.title.empty()
          ? meta.title.c_str()
          : file_name[0] ? file_name : id.c_str());
  cJSON_AddBoolToObject(data, "installed", is_installed);
  cJSON_AddStringToObject(data, "platform",
                          is_installed ? meta.platform.c_str() : "");
  if (is_installed)
    cJSON_AddStringToObject(data, "icon",
                            ("/api/v1/apps/" + id + "/icon").c_str());
  else
    cJSON_AddNullToObject(data, "icon");
  add_nullable_string(data, "installed_version", installed);
  cJSON_AddStringToObject(data, "version", shown.c_str());
  cJSON_AddItemToObject(data, "versions",
                        json_strings(found->second.versions));
  cJSON_AddBoolToObject(
      data, "match", remote_cheats::has_version(found->second, token));
  cJSON_AddBoolToObject(data, "running", running);
  cJSON_AddBoolToObject(data, "live", live);
  add_nullable_string(
      data, "session",
      live ? onion_cjson::string_item(root.get(), "sessionId", "") : "");
  add_nullable_string(data, "reason", live ? "" : reason);
  cJSON_AddNumberToObject(data, "count", count);
  cJSON_AddItemToObject(data, "groups", groups);
  ok(res, data);
}

void toggle(Request &req, Response &res) {
  std::string title_id;
  if (!read_title_id(req, res, &title_id))
    return;
  Json body = json_body(req, res);
  if (!body)
    return;
  const std::string session =
      onion_cjson::string_item(body.get(), "session", "");
  const std::string key = onion_cjson::string_item(body.get(), "key", "");
  const cJSON *enabled = onion_cjson::item(body.get(), "enabled");
  if (session.empty() || session.size() > 128 ||
      !remote_cheats::valid_key(key) || !cJSON_IsBool(enabled)) {
    fail(res, 400, "invalid_value",
         "Send the session, the cheat's key and enabled true or false.");
    return;
  }
  std::string status;
  if (aniketos::cheats::CheatService::instance().toggle(
          session, key, cJSON_IsTrue(enabled), status) < 0) {
    fail(res, 422, "failed",
         status.empty()
             ? "The cheat could not be changed; reload the list."
             : status.c_str());
    return;
  }
  changed("cheats");
  cJSON *data = cJSON_CreateObject();
  cJSON_AddStringToObject(data, "key", key.c_str());
  cJSON_AddBoolToObject(data, "enabled", cJSON_IsTrue(enabled));
  cJSON_AddStringToObject(data, "status", status.c_str());
  ok(res, data);
}

using aniketos::cheats::sync::CheatSyncService;
using aniketos::cheats::sync::CheatSyncStatus;

const char *state_name(CheatSyncStatus::State state) {
  switch (state) {
  case CheatSyncStatus::State::Idle:
    return "idle";
  case CheatSyncStatus::State::Running:
    return "running";
  case CheatSyncStatus::State::Ok:
    return "ok";
  case CheatSyncStatus::State::Error:
    return "error";
  }
  return "idle";
}

void start(Request &, Response &res) {
  const auto result =
      CheatSyncService::instance().start(g_settings.snapshot(), nullptr, nullptr);
  if (result == CheatSyncService::StartResult::AlreadyRunning)
    fail(res, 409, "busy", "Cheats are already downloading.");
  else if (result == CheatSyncService::StartResult::Rejected)
    fail(res, 422, "failed", "The cheat download was refused.");
  else
    ok(res, cheats_json(CheatSyncService::instance().status()), 202);
}

void get_sync(Request &, Response &res) {
  ok(res, cheats_json(CheatSyncService::instance().status()));
}

void cancel_sync(Request &req, Response &res) {
  const CheatSyncStatus status = CheatSyncService::instance().status();
  uint32_t id = 0;
  if (!task_param(req, res, status.task_id, &id))
    return;
  if (!CheatSyncService::instance().cancel(id)) {
    fail(res, 409, "not_running", "This task is not running.");
    return;
  }
  ok(res, cheats_json(CheatSyncService::instance().status()));
}

}

cJSON *cheats_json(const CheatSyncStatus &status) {
  cJSON *out = cJSON_CreateObject();
  cJSON_AddNumberToObject(out, "task_id", status.task_id);
  cJSON_AddStringToObject(out, "state", state_name(status.state));
  cJSON_AddStringToObject(out, "phase", status.phase.c_str());
  cJSON_AddNumberToObject(out, "progress", status.progress_percent);
  cJSON_AddNumberToObject(out, "completed",
                          static_cast<double>(status.completed));
  cJSON_AddNumberToObject(out, "total",
                          static_cast<double>(status.total));
  cJSON_AddStringToObject(out, "error", status.error.c_str());
  cJSON_AddStringToObject(
      out, "mirror",
      status.mirror == aniketos::cheats::sync::CheatMirrorId::Cnb ? "cnb"
                                                                  : "github");
  cJSON_AddStringToObject(out, "catalog", status.catalog_id.c_str());
  return out;
}

void register_cheats() {
  route(Method::Get, "/api/v1/cheats", Authed, list_games);
  route(Method::Get, "/api/v1/cheats/{title_id}", Authed, get_game);
  route(Method::Post, "/api/v1/cheats/{title_id}/toggle", Authed | Mutating,
        toggle);
  route(Method::Get, "/api/v1/cheats/sync", Authed, get_sync);
  route(Method::Post, "/api/v1/cheats/sync", Authed | Mutating, start);
  route(Method::Delete, "/api/v1/cheats/sync/tasks/{id}", Authed | Mutating,
        cancel_sync);
}

}
