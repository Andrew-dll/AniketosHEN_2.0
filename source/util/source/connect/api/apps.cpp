#include "api_common.hpp"
#include "connect/api.hpp"
#include "connect/bridge.hpp"
#include "connect/presence.hpp"
#include "remote_apps.hpp"
#include "util_platform.h"

#include <aniketos/distribution.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <dirent.h>
#include <fcntl.h>
#include <initializer_list>
#include <mutex>
#include <pthread.h>
#include <set>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <utility>
#include <vector>

namespace web::api {
namespace {

constexpr std::array<const char *, 3> kTitleRoots = {
    "/user/app", "/user/appmeta", "/user/appmeta/external"};
constexpr const char *kHiddenFile =
    ANIKETOS_DIST_USER_DATA_ROOT "/hidden_apps.json";
constexpr size_t kMaxParam = 256 * 1024;

struct App {
  std::string id;
  std::string location;
  remote_apps::Meta meta;
  long long size = -1;
};

struct FolderStamp {
  time_t seconds = 0;
  long nanoseconds = 0;

  bool operator==(const FolderStamp &other) const {
    return seconds == other.seconds && nanoseconds == other.nanoseconds;
  }
};

struct Library {
  std::mutex mutex;
  bool scanned = false;
  std::array<FolderStamp, kTitleRoots.size()> stamps{};
  time_t scanned_at = 0;
  std::vector<App> apps;
};

Library library;

struct Running {
  std::string title_id;
  int app_id = -1;
};

struct Param {
  cJSON *json = nullptr;
  bool ps4 = false;
};

bool read_file(const std::string &path, size_t max, std::string &out) {
  char *buffer = nullptr;
  size_t size = 0;
  if (util_file_read_alloc(path.c_str(), &buffer, &size, max) < 0)
    return false;
  out.assign(buffer, size);
  std::free(buffer);
  return true;
}

bool stat_path(const std::string &path, struct stat *out = nullptr) {
  struct stat info {};
  if (stat(path.c_str(), &info) != 0)
    return false;
  if (out)
    *out = info;
  return true;
}

std::array<std::string, 4> meta_dirs(const std::string &id) {
  return {"/user/appmeta/" + id, "/user/appmeta/external/" + id,
          "/system_data/priv/appmeta/" + id, "/user/app/" + id + "/sce_sys"};
}

Param read_param(const std::string &id) {
  const auto dirs = meta_dirs(id);
  std::string text;
  for (const std::string &dir : dirs) {
    if (!read_file(dir + "/param.sfo", kMaxParam, text))
      continue;
    if (cJSON *sfo = remote_apps::sfo_json(text))
      return {sfo, true};
  }
  for (const std::string &dir : dirs) {
    if (!read_file(dir + "/param.json", kMaxParam, text))
      continue;
    if (cJSON *param = remote_apps::param_json(text))
      return {param, false};
  }
  return {};
}

bool read_app(const std::string &id, App &app) {
  if (!title_meta(id, &app.meta))
    return false;
  app.id = id;
  const std::string dir = "/user/app/" + id;
  if (stat_path(dir + "/mount.lnk"))
    app.location = "dump";
  else if (stat_path(dir))
    app.location = "internal";
  else
    app.location = "external";
  struct stat info {};
  app.size = stat_path(dir + "/app.pkg", &info) && S_ISREG(info.st_mode)
                 ? static_cast<long long>(info.st_size)
                 : -1;
  return true;
}

std::string lowercase(std::string text) {
  for (char &ch : text) {
    ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
  }
  return text;
}

void refresh_locked(bool force) {
  std::array<FolderStamp, kTitleRoots.size()> stamps{};
  for (size_t i = 0; i < kTitleRoots.size(); ++i) {
    struct stat info {};
    if (stat_path(kTitleRoots[i], &info))
      stamps[i] = FolderStamp{info.st_mtim.tv_sec, info.st_mtim.tv_nsec};
  }
  if (!force && library.scanned && stamps == library.stamps)
    return;
  std::set<std::string> ids;
  for (const char *root : kTitleRoots) {
    DIR *dir = opendir(root);
    if (!dir)
      continue;
    while (const dirent *entry = readdir(dir)) {
      if (remote_apps::valid_title_id(entry->d_name))
        ids.insert(entry->d_name);
    }
    closedir(dir);
  }
  std::vector<App> apps;
  for (const std::string &id : ids) {
    App app;
    if (read_app(id, app))
      apps.push_back(std::move(app));
  }
  std::sort(apps.begin(), apps.end(), [](const App &left, const App &right) {
    return lowercase(left.meta.title) < lowercase(right.meta.title);
  });
  library.apps = std::move(apps);
  library.stamps = stamps;
  library.scanned = true;
  library.scanned_at = time(nullptr);
}

std::set<std::string> hidden_titles() {
  std::set<std::string> titles;
  std::string text;
  if (!read_file(kHiddenFile, 64 * 1024, text))
    return titles;
  Json root = json(onion_cjson::parse_exact(text.data(), text.size()));
  const cJSON *entry = nullptr;
  cJSON_ArrayForEach(entry, onion_cjson::item(root.get(), "hidden")) {
    if (cJSON_IsString(entry) && entry->valuestring)
      titles.insert(entry->valuestring);
  }
  return titles;
}

Running running_now() {
  Running state;
  std::string reply;
  if (bridge_call("apps.running", "{}", reply, 1500)) {
    Json root = json(onion_cjson::parse_exact(reply.data(), reply.size()));
    state.title_id = onion_cjson::string_item(root.get(), "title_id", "");
    state.app_id = onion_cjson::int_item(root.get(), "app_id", -1);
    return state;
  }
  game_context_t game{};
  if (util_get_running_bigapp(&game) == 0 && game.title_id[0]) {
    state.title_id = game.title_id;
    state.app_id = game.appid;
  }
  return state;
}

cJSON *running_json(const Running &state) {
  if (state.title_id.empty())
    return cJSON_CreateNull();
  cJSON *object = cJSON_CreateObject();
  cJSON_AddStringToObject(object, "title_id", state.title_id.c_str());
  cJSON_AddNumberToObject(object, "app_id", state.app_id);
  return object;
}

cJSON *app_json(const App &app, const std::set<std::string> &hidden,
                const Running &running) {
  cJSON *object = cJSON_CreateObject();
  cJSON_AddStringToObject(object, "title_id", app.id.c_str());
  cJSON_AddStringToObject(object, "title", app.meta.title.c_str());
  cJSON_AddStringToObject(object, "content_id", app.meta.content_id.c_str());
  cJSON_AddStringToObject(object, "version", app.meta.version.c_str());
  cJSON_AddStringToObject(object, "platform", app.meta.platform.c_str());
  cJSON_AddStringToObject(object, "category", app.meta.category.c_str());
  cJSON_AddStringToObject(object, "location", app.location.c_str());
  if (app.size >= 0)
    cJSON_AddNumberToObject(object, "size", static_cast<double>(app.size));
  else
    cJSON_AddNullToObject(object, "size");
  cJSON_AddBoolToObject(object, "hidden", hidden.count(app.id) > 0);
  cJSON_AddBoolToObject(object, "running", running.title_id == app.id);
  cJSON_AddStringToObject(object, "icon",
                          ("/api/v1/apps/" + app.id + "/icon").c_str());
  return object;
}

bool title_param(const Request &req, Response &res, std::string *out) {
  const auto found = req.params.find("title_id");
  if (found == req.params.end() || !remote_apps::valid_title_id(found->second)) {
    fail(res, 400, "invalid_id", "Not a title id (4 capital letters and 5 digits).");
    return false;
  }
  *out = found->second;
  return true;
}

bool find_app(const Request &req, Response &res, App *out) {
  std::string id;
  if (!title_param(req, res, &id))
    return false;
  std::lock_guard<std::mutex> lock(library.mutex);
  refresh_locked(false);
  for (const App &app : library.apps) {
    if (app.id == id) {
      *out = app;
      return true;
    }
  }
  fail(res, 404, "not_found", "That title is not installed.");
  return false;
}

void list_apps(Request &req, Response &res) {
  const auto refresh = req.query.find("refresh");
  const bool force = refresh != req.query.end() && refresh->second == "1";
  const std::set<std::string> hidden = hidden_titles();
  const Running running = running_now();
  cJSON *data = cJSON_CreateObject();
  cJSON *items = cJSON_AddArrayToObject(data, "items");
  {
    std::lock_guard<std::mutex> lock(library.mutex);
    refresh_locked(force);
    for (const App &app : library.apps)
      cJSON_AddItemToArray(items, app_json(app, hidden, running));
    cJSON_AddNumberToObject(data, "scanned_at",
                            static_cast<double>(library.scanned_at));
  }
  cJSON_AddItemToObject(data, "running", running_json(running));
  ok(res, data);
}

void get_app(Request &req, Response &res) {
  App app;
  if (!find_app(req, res, &app))
    return;
  const std::string &id = app.id;
  cJSON *data = app_json(app, hidden_titles(), running_now());
  const Param param = read_param(id);
  cJSON_AddItemToObject(data, "param",
                        param.json ? param.json : cJSON_CreateNull());
  struct stat info {};
  if (stat_path("/user/patch/" + id + "/patch.pkg", &info) &&
      S_ISREG(info.st_mode)) {
    cJSON *patch = cJSON_AddObjectToObject(data, "patch");
    cJSON_AddNumberToObject(patch, "size",
                            static_cast<double>(info.st_size));
  } else {
    cJSON_AddNullToObject(data, "patch");
  }
  std::string mount_path;
  if (read_file("/user/app/" + id + "/mount.lnk", 1024, mount_path)) {
    mount_path.resize(strnlen(mount_path.c_str(), mount_path.size()));
    while (!mount_path.empty() &&
           std::isspace(static_cast<unsigned char>(mount_path.back()))) {
      mount_path.pop_back();
    }
  }
  if (!mount_path.empty() && mount_path[0] == '/')
    cJSON_AddStringToObject(data, "mount_path", mount_path.c_str());
  else
    cJSON_AddNullToObject(data, "mount_path");
  ok(res, data);
}

void send_picture(Request &req, Response &res,
                  std::initializer_list<const char *> names,
                  const char *missing_message) {
  std::string id;
  if (!title_param(req, res, &id))
    return;
  for (const char *name : names) {
    for (const std::string &dir : meta_dirs(id)) {
      const std::string path = dir + "/" + name;
      const int fd = open(path.c_str(), O_RDONLY);
      if (fd < 0)
        continue;
      struct stat info {};
      if (fstat(fd, &info) != 0 || !S_ISREG(info.st_mode)) {
        close(fd);
        continue;
      }
      const std::string etag =
          "\"" + std::to_string(static_cast<long long>(info.st_mtime)) + "-" +
          std::to_string(static_cast<long long>(info.st_size)) + "\"";
      res.headers.emplace_back("Cache-Control", "private, max-age=3600");
      res.headers.emplace_back("ETag", etag);
      const auto if_none_match = req.headers.find("if-none-match");
      if (if_none_match != req.headers.end() &&
          if_none_match->second.find(etag) != std::string::npos) {
        close(fd);
        res.status = 304;
        res.content_type.clear();
        return;
      }
      res.status = 200;
      res.content_type = "image/png";
      res.file_fd = fd;
      res.file_length = static_cast<long long>(info.st_size);
      return;
    }
  }
  fail(res, 404, "not_found", missing_message);
}

void get_icon(Request &req, Response &res) {
  send_picture(req, res, {"icon0.png"}, "This title has no icon.");
}

void get_background(Request &req, Response &res) {
  send_picture(req, res, {"pic1.png", "pic0.png"},
               "This title has no background picture.");
}

void launch(Request &req, Response &res) {
  App app;
  if (!find_app(req, res, &app))
    return;
  cJSON *args = cJSON_CreateObject();
  cJSON_AddStringToObject(args, "title_id", app.id.c_str());
  cJSON *data = nullptr;
  if (!bridge_json(res, "apps.launch", args, 15000, &data))
    return;
  const int status =
      cJSON_IsTrue(onion_cjson::item(data, "already_running")) ? 200 : 202;
  ok(res, data, status);
}

void close_app(Request &req, Response &res) {
  std::string id;
  if (req.params.count("title_id") > 0 && !title_param(req, res, &id))
    return;
  cJSON *args = cJSON_CreateObject();
  if (!id.empty())
    cJSON_AddStringToObject(args, "title_id", id.c_str());
  bridge_answer(res, "apps.close", args, 10000);
}

void *ticker(void *) {
  std::string last_key;
  for (;;) {
    sleep(1);
    if (sse_stream_count() <= 0) {
      last_key.clear();
      continue;
    }
    const Running current = running_now();
    presence_seen(current.title_id);
    const std::string key =
        current.title_id + ":" + std::to_string(current.app_id);
    if (key == last_key)
      continue;
    last_key = key;
    cJSON *event = cJSON_CreateObject();
    if (current.title_id.empty())
      cJSON_AddNullToObject(event, "title_id");
    else
      cJSON_AddStringToObject(event, "title_id", current.title_id.c_str());
    cJSON_AddNumberToObject(event, "app_id",
                            current.title_id.empty() ? -1 : current.app_id);
    cJSON_AddBoolToObject(event, "running", !current.title_id.empty());
    sse_broadcast("app", onion_cjson::print_owned(event));
  }
  return nullptr;
}

}

std::string running_title() { return running_now().title_id; }

std::vector<std::pair<std::string, remote_apps::Meta>> installed_titles() {
  std::vector<std::pair<std::string, remote_apps::Meta>> titles;
  std::lock_guard<std::mutex> lock(library.mutex);
  refresh_locked(false);
  for (const App &app : library.apps)
    titles.emplace_back(app.id, app.meta);
  return titles;
}

bool title_meta(const std::string &id, remote_apps::Meta *meta) {
  const Param param = read_param(id);
  if (!param.json)
    return false;
  Json document = json(param.json);
  *meta = param.ps4 ? remote_apps::meta_from_sfo(id, document.get())
                    : remote_apps::meta_from_param(id, document.get());
  return true;
}

void register_apps() {
  route(Method::Get, "/api/v1/apps", Authed, list_apps);
  route(Method::Get, "/api/v1/apps/{title_id}", Authed, get_app);
  route(Method::Get, "/api/v1/apps/{title_id}/icon", Authed, get_icon);
  route(Method::Get, "/api/v1/apps/{title_id}/background", Authed,
        get_background);
  route(Method::Post, "/api/v1/apps/{title_id}/launch",
        Authed | Mutating | Dangerous, launch);
  route(Method::Post, "/api/v1/apps/running/close",
        Authed | Mutating | Dangerous, close_app);
  route(Method::Post, "/api/v1/apps/{title_id}/close",
        Authed | Mutating | Dangerous, close_app);
  pthread_t thread;
  if (pthread_create(&thread, nullptr, ticker, nullptr) == 0)
    pthread_detach(thread);
}

}
