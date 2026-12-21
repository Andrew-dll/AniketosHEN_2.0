#include "aniketos_shell/home/web_tiles.hpp"

#include "aniketos_shell/home/home_tabs_store.hpp"
#include "aniketos_shell/rn_scripts/js_string.hpp"
#include "aniketos_ui/small_file.hpp"
#include "hooked_funcs.hpp"
#include "onion_cjson.hpp"
#include "toolbox_i18n.hpp"
#include "web_icon.hpp"

#include <aniketos/distribution.h>
#include <aniketos/fs.h>
#include <aniketos/ipc_client.hpp>
#include <algorithm>
#include <cstdio>
#include <ctime>
#include <memory>
#include <mutex>
#include <pthread.h>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

namespace WebTiles {
namespace {

using toolbox_i18n::tr;

constexpr const char *kTilesFile =
    ANIKETOS_DIST_USER_DATA_ROOT "/web_tiles.json";
constexpr const char *kIconDir = ANIKETOS_DIST_USER_DATA_ROOT "/web_tiles";
constexpr size_t kMaxTiles = 8;
constexpr time_t kIconWaitSeconds = 40;

struct Tile {
  std::string id;
  std::string url;
  std::string name;
  std::string icon;
};

struct Request {
  bool add = false;
  std::string url;
  std::string title;
};

struct PendingIcon {
  std::string id;
  time_t since = 0;
};

std::mutex s_mutex;
bool s_loaded = false;
std::vector<Tile> s_tiles;
unsigned s_revision = 1;

std::mutex s_request_mutex;
std::vector<Request> s_requests;

std::vector<PendingIcon> s_pending;
time_t s_last_icon_check = 0;

std::string icon_path(const std::string &id) {
  return std::string(kIconDir) + "/" + id + ".png";
}

void load_locked() {
  if (s_loaded)
    return;
  s_loaded = true;
  std::string text;
  if (!AniketosUI::ReadSmallFile(kTilesFile, 128 * 1024, text))
    return;
  onion_cjson::Root root(text);
  if (!root)
    return;
  cJSON *tiles = cJSON_GetObjectItemCaseSensitive(root.get(), "tiles");
  const cJSON *item = nullptr;
  cJSON_ArrayForEach(item, tiles) {
    Tile tile;
    tile.id = onion_cjson::string_item(item, "id", "");
    tile.url = onion_cjson::string_item(item, "url", "");
    tile.name = onion_cjson::string_item(item, "name", "");
    tile.icon = onion_cjson::string_item(item, "icon", "");
    if (!WebIcon::ValidTileId(tile.id) || !WebIcon::ValidPageUrl(tile.url) ||
        s_tiles.size() >= kMaxTiles)
      continue;
    if (tile.icon.empty()) {
      const std::string path = icon_path(tile.id);
      if (if_exists(path.c_str()))
        tile.icon = path;
    }
    s_tiles.push_back(tile);
  }
}

void save_locked() {
  cJSON *root = cJSON_CreateObject();
  if (!root)
    return;
  cJSON *array = cJSON_AddArrayToObject(root, "tiles");
  if (!array) {
    cJSON_Delete(root);
    return;
  }
  for (const Tile &tile : s_tiles) {
    cJSON *item = cJSON_CreateObject();
    if (!item) {
      cJSON_Delete(root);
      return;
    }
    if (!cJSON_AddStringToObject(item, "id", tile.id.c_str()) ||
        !cJSON_AddStringToObject(item, "url", tile.url.c_str()) ||
        !cJSON_AddStringToObject(item, "name", tile.name.c_str()) ||
        !cJSON_AddStringToObject(item, "icon", tile.icon.c_str()) ||
        !cJSON_AddItemToArray(array, item)) {
      cJSON_Delete(item);
      cJSON_Delete(root);
      return;
    }
  }
  const std::string text = onion_cjson::print_owned(root, true);
  if (text.empty() || !write_file_atomic(kTilesFile, text.data(), text.size()))
    return;
  chmod(kTilesFile, 0644);
}

void changed_locked() {
  ++s_revision;
  save_locked();
}

std::string next_id_locked() {
  for (int number = 1;; ++number) {
    char id[16];
    std::snprintf(id, sizeof(id), "WEBT%05d", number);
    const bool used = std::any_of(
        s_tiles.begin(), s_tiles.end(),
        [&](const Tile &tile) { return tile.id == id; });
    if (!used)
      return id;
  }
}

std::string host_of(const std::string &url) {
  const size_t scheme = url.find("://");
  const size_t start = scheme == std::string::npos ? 0 : scheme + 3;
  return url.substr(start, url.find_first_of(":/?#", start) - start);
}

void *ask_for_icon(void *raw) {
  const std::unique_ptr<Tile> tile(static_cast<Tile *>(raw));
  (void)IPC_Client::getInstance(true).WebTileIcon(tile->id, tile->url,
                                                 tile->name);
  return nullptr;
}

void add_tile(const std::string &url, const std::string &title) {
  Tile tile;
  bool list_full = false;
  {
    std::lock_guard<std::mutex> lock(s_mutex);
    load_locked();
    const bool duplicate = std::any_of(
        s_tiles.begin(), s_tiles.end(),
        [&](const Tile &known) { return known.url == url; });
    if (duplicate)
      return;
    if (s_tiles.size() >= kMaxTiles) {
      list_full = true;
    } else {
      tile.id = next_id_locked();
      tile.url = url;
      tile.name = HomeTabsStore::CleanName(title);
      if (tile.name.empty())
        tile.name = HomeTabsStore::CleanName(host_of(url));
      s_tiles.insert(s_tiles.begin(), tile);
      changed_locked();
    }
  }
  if (list_full) {
    notify("%s", tr("web_tiles.list_full"));
    return;
  }
  notify("%s", tr("web_tiles.added"));
  s_pending.push_back({tile.id, std::time(nullptr)});
  auto copy = std::make_unique<Tile>(tile);
  pthread_t thread;
  if (pthread_create(&thread, nullptr, ask_for_icon, copy.get()) == 0) {
    copy.release();
    pthread_detach(thread);
  }
}

void remove_tile(const std::string &url) {
  std::string id;
  {
    std::lock_guard<std::mutex> lock(s_mutex);
    load_locked();
    const auto at = std::find_if(
        s_tiles.begin(), s_tiles.end(),
        [&](const Tile &tile) { return tile.url == url; });
    if (at == s_tiles.end())
      return;
    id = at->id;
    s_tiles.erase(at);
    changed_locked();
  }
  s_pending.erase(std::remove_if(s_pending.begin(), s_pending.end(),
                                 [&](const PendingIcon &pending) {
                                   return pending.id == id;
                                 }),
                  s_pending.end());
  unlink(icon_path(id).c_str());
  notify("%s", tr("web_tiles.removed"));
}

void look_for_icons() {
  if (s_pending.empty())
    return;
  const time_t now = std::time(nullptr);
  if (now == s_last_icon_check)
    return;
  s_last_icon_check = now;
  for (size_t i = 0; i < s_pending.size();) {
    const std::string id = s_pending[i].id;
    const std::string path = icon_path(id);
    if (if_exists(path.c_str())) {
      bool updated = false;
      {
        std::lock_guard<std::mutex> lock(s_mutex);
        for (Tile &tile : s_tiles) {
          if (tile.id == id) {
            tile.icon = path;
            updated = true;
            break;
          }
        }
        if (updated)
          changed_locked();
      }
    } else if (now - s_pending[i].since < kIconWaitSeconds) {
      ++i;
      continue;
    }
    s_pending.erase(s_pending.begin() + static_cast<ptrdiff_t>(i));
  }
}

const char kInjectedScript[] =
#include "../rn_scripts/web_browser_inject_js.inc"
    ;

}

std::string ScriptConfig() {
  std::string urls;
  {
    std::lock_guard<std::mutex> lock(s_mutex);
    load_locked();
    for (const Tile &tile : s_tiles) {
      if (!urls.empty())
        urls += ", ";
      urls += JsString(tile.url);
    }
  }
  return "globalThis.__aniketosWeb = {tiles: [" + urls + "], fullscreen: " +
         JsString(tr("web_tiles.fullscreen")) + ", addHome: " +
         JsString(tr("web_tiles.add")) + ", removeHome: " +
         JsString(tr("web_tiles.remove")) + "};";
}

const char *InjectedScript() { return kInjectedScript; }

std::string HomeState() {
  std::lock_guard<std::mutex> lock(s_mutex);
  load_locked();
  std::string tiles;
  for (const Tile &tile : s_tiles) {
    if (!tiles.empty())
      tiles += ",";
    tiles += "{\"id\":" + JsString(tile.id) + ",\"url\":" +
             JsString(tile.url) + ",\"name\":" + JsString(tile.name) +
             ",\"icon\":" + JsString(tile.icon) + "}";
  }
  return "{\"rev\":" + std::to_string(s_revision) + ",\"tiles\":[" + tiles +
         "]}";
}

void HandleScriptMessage(const std::string &message) {
  onion_cjson::Root root(message);
  if (!root)
    return;
  const std::string op = onion_cjson::string_item(root.get(), "op", "");
  if (op != "add" && op != "remove")
    return;
  Request request;
  request.add = op == "add";
  request.url = onion_cjson::string_item(root.get(), "url", "");
  request.title = onion_cjson::string_item(root.get(), "title", "");
  if (!WebIcon::ValidPageUrl(request.url))
    return;
  std::lock_guard<std::mutex> lock(s_request_mutex);
  s_requests.push_back(request);
}

void Tick() {
  std::vector<Request> requests;
  {
    std::lock_guard<std::mutex> lock(s_request_mutex);
    requests.swap(s_requests);
  }
  for (const Request &request : requests) {
    if (request.add)
      add_tile(request.url, request.title);
    else
      remove_tile(request.url);
  }
  look_for_icons();
}

}
