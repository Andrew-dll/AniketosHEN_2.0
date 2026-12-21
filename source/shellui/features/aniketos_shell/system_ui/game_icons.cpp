#include "aniketos_shell/system_ui/game_icons.hpp"

#include "aniketos_shell/home/title_info.hpp"
#include "aniketos_shell/core/host_scene.hpp"
#include "aniketos_shell/system_ui/account_avatar.hpp"
#include "aniketos_shell/system_ui/avatar_codec.h"
#include "aniketos_shell/system_ui/game_icon_uri.hpp"
#include "aniketos_shell/rn_scripts/js_string.hpp"
#include "aniketos_ui/home_scene.hpp"
#include "aniketos_ui/mono_reflect.hpp"
#include "aniketos_ui/small_file.hpp"
#include "hooked_funcs.hpp"
#include "onion_cjson.hpp"
#include "x5guard/diag.hpp"

#include <aniketos/distribution.h>
#include <aniketos/fs.h>
#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <dirent.h>
#include <iterator>
#include <pthread.h>
#include <string>
#include <sys/stat.h>
#include <utility>
#include <vector>

namespace GameIcons {
namespace {

namespace Reflect = AniketosUI::Reflect;
namespace HomeScene = AniketosUI::HomeScene;

constexpr const char *kIconDirectory =
    ANIKETOS_DIST_USER_DATA_ROOT "/ShellUI/icons";
constexpr const char *kCacheDirectory =
    ANIKETOS_DIST_USER_DATA_ROOT "/ShellUI/icons/cache";
constexpr const char *kIconExtensions[] = {".gif", ".webp", ".png", ".jpg",
                                           ".jpeg"};
constexpr size_t kMaxBoxes = 32;
constexpr int kMaxAnimated = 6;
constexpr size_t kMaxInspectedBytes = 2 * 1024 * 1024;
constexpr size_t kMaxLogKeys = 128;
constexpr int kVerifyFrames = 30;
constexpr int kPlaybackFrames = 15;
constexpr int32_t kAnimationNone = -1;
constexpr int32_t kAnimationPlaying = 0;
constexpr int32_t kAnimationStopped = 1;
constexpr int32_t kAnimationPaused = 2;

enum Stage { kTryAnimated, kTryStill, kTrySystem, kLoaded };

struct TrackedBox {
  uint32_t box = 0;
  uint32_t action = 0;
  std::string uri;
  std::string source;
  std::string path;
  bool set_image = false;
  bool animated = false;
  bool replayed = false;
  Stage stage = kTryAnimated;
  int frames = 0;
};

struct ScannedIcon {
  std::string id;
  std::string path;
  size_t rank = 0;
};

struct InspectedFile {
  std::string path;
  off_t size = 0;
  time_t mtime = 0;
  bool plays = false;
};

std::vector<TrackedBox> s_boxes;
std::vector<ScannedIcon> s_icons;
time_t s_scanned_mtime = -1;
std::vector<InspectedFile> s_inspected;
std::vector<std::string> s_logged_keys;
int s_playback_tick = 0;

std::vector<std::string> s_fit_queue;
std::vector<std::string> s_fit_failed;
std::string s_fit_source;
std::string s_fit_cache_path;
std::atomic<bool> s_fit_running{false};
std::atomic<bool> s_fit_done{false};
std::atomic<bool> s_fit_ok{false};

constexpr const char *kAssociationsFile =
    ANIKETOS_DIST_USER_DATA_ROOT "/game_icons.json";
std::vector<std::pair<std::string, std::string>> s_associations;
time_t s_associations_mtime = static_cast<time_t>(-1);

bool file_info(const std::string &path, struct stat &info) {
  return stat(path.c_str(), &info) == 0 && S_ISREG(info.st_mode) &&
         info.st_size > 0;
}

bool is_supported_icon_name(const std::string &name) {
  if (name.empty() || name[0] == '.')
    return false;
  for (const char raw : name) {
    const unsigned char ch = static_cast<unsigned char>(raw);
    if (ch < 0x20 || ch == '"' || ch == '\\' || ch == '/')
      return false;
  }
  const size_t dot = name.rfind('.');
  if (dot == std::string::npos || dot == 0)
    return false;
  std::string extension = name.substr(dot);
  std::transform(extension.begin(), extension.end(), extension.begin(),
                 [](unsigned char c) {
                   return static_cast<char>(std::tolower(c));
                 });
  for (const char *known : kIconExtensions) {
    if (extension == known)
      return true;
  }
  return false;
}

std::string icon_path_for_file(const std::string &file_name) {
  const std::string path = std::string(kIconDirectory) + "/" + file_name;
  struct stat info {};
  return file_info(path, info) ? path : std::string();
}

void load_associations() {
  struct stat info {};
  const time_t mtime = stat(kAssociationsFile, &info) == 0 ? info.st_mtime : 0;
  if (mtime == s_associations_mtime)
    return;
  s_associations_mtime = mtime;
  s_associations.clear();
  if (!mtime)
    return;
  std::string text;
  if (!AniketosUI::ReadSmallFile(kAssociationsFile, 64 * 1024, text))
    return;
  onion_cjson::Root root(text);
  if (!root)
    return;
  const cJSON *games = onion_cjson::item(root.get(), "games");
  if (!cJSON_IsObject(games))
    return;
  for (const cJSON *entry = games->child; entry; entry = entry->next) {
    if (!entry->string || !cJSON_IsString(entry) || !entry->valuestring)
      continue;
    if (!AniketosShell::TitleInfo::Usable(entry->string) ||
        !is_supported_icon_name(entry->valuestring))
      continue;
    s_associations.emplace_back(entry->string, entry->valuestring);
  }
}

std::string mapped_icon_path(const std::string &id) {
  load_associations();
  for (const auto &[title, file_name] : s_associations) {
    if (title != id)
      continue;
    const std::string path = icon_path_for_file(file_name);
    if (!path.empty())
      return path;
  }
  return {};
}

bool save_associations() {
  std::string body = "{\"version\":1,\"games\":{";
  for (size_t i = 0; i < s_associations.size(); ++i) {
    if (i)
      body += ",";
    body += "\"" + s_associations[i].first + "\":\"" +
            s_associations[i].second + "\"";
  }
  body += "}}\n";
  s_associations_mtime = static_cast<time_t>(-1);
  if (!write_file_atomic(kAssociationsFile, body.data(), body.size()))
    return false;
  chmod(kAssociationsFile, 0644);
  return true;
}

bool log_once(const std::string &key) {
  if (std::find(s_logged_keys.begin(), s_logged_keys.end(), key) !=
      s_logged_keys.end())
    return false;
  if (s_logged_keys.size() >= kMaxLogKeys)
    s_logged_keys.erase(s_logged_keys.begin());
  s_logged_keys.push_back(key);
  return true;
}

void scan_icon_directory() {
  struct stat folder {};
  const time_t mtime =
      stat(kIconDirectory, &folder) == 0 ? folder.st_mtime : 0;
  if (mtime == s_scanned_mtime)
    return;
  s_scanned_mtime = mtime;
  s_icons.clear();
  DIR *handle = opendir(kIconDirectory);
  if (!handle)
    return;
  while (dirent *entry = readdir(handle)) {
    const std::string name = entry->d_name;
    if (name.size() < 10 || name[9] != '.')
      continue;
    std::string id = name.substr(0, 9);
    std::string extension = name.substr(9);
    std::transform(id.begin(), id.end(), id.begin(), [](unsigned char ch) {
      return static_cast<char>(std::toupper(ch));
    });
    std::transform(extension.begin(), extension.end(), extension.begin(),
                   [](unsigned char ch) {
                     return static_cast<char>(std::tolower(ch));
                   });
    const auto found =
        std::find_if(std::begin(kIconExtensions), std::end(kIconExtensions),
                     [&](const char *known) { return extension == known; });
    const std::string path = std::string(kIconDirectory) + "/" + name;
    struct stat info {};
    if (found == std::end(kIconExtensions) || !GameIconUri::IsTitleId(id) ||
        !file_info(path, info))
      continue;
    const size_t rank =
        static_cast<size_t>(found - std::begin(kIconExtensions));
    auto same = std::find_if(
        s_icons.begin(), s_icons.end(),
        [&](const ScannedIcon &icon) { return icon.id == id; });
    if (same == s_icons.end())
      s_icons.push_back({id, path, rank});
    else if (rank < same->rank)
      *same = {id, path, rank};
  }
  closedir(handle);
}

std::string icon_path_for(const std::string &id) {
  const std::string mapped = mapped_icon_path(id);
  if (!mapped.empty())
    return mapped;
  scan_icon_directory();
  for (const ScannedIcon &icon : s_icons) {
    if (icon.id == id)
      return icon.path;
  }
  return {};
}

std::string fitted_cache_path(const std::string &source) {
  const std::string name = AniketosUI::FileName(source);
  return std::string(kCacheDirectory) + "/" +
         name.substr(0, name.rfind('.')) + "_fit.gif";
}

std::string fit_failure_key(const std::string &source) {
  struct stat info {};
  return source + "|" +
         std::to_string(file_info(source, info) ? info.st_mtime : 0);
}

bool fit_pending(const std::string &source) {
  return (s_fit_running.load() && s_fit_source == source) ||
         std::find(s_fit_queue.begin(), s_fit_queue.end(), source) !=
             s_fit_queue.end();
}

void *fit_worker(void *) {
  char error[256] = {};
  const int result = avatar_codec_fit(
      s_fit_source.c_str(), s_fit_cache_path.c_str(), error, sizeof(error));
  s_fit_ok.store(result == 0);
  s_fit_done.store(true);
  return nullptr;
}

void start_next_fit() {
  if (s_fit_running.load() || s_fit_queue.empty())
    return;
  s_fit_source = s_fit_queue.front();
  s_fit_queue.erase(s_fit_queue.begin());
  s_fit_cache_path = fitted_cache_path(s_fit_source);
  s_fit_done.store(false);
  s_fit_running.store(true);
  pthread_t thread{};
  if (pthread_create(&thread, nullptr, fit_worker, nullptr) != 0) {
    s_fit_running.store(false);
    s_fit_failed.push_back(fit_failure_key(s_fit_source));
    return;
  }
  pthread_detach(thread);
}

std::string resolved_icon_path(const std::string &source) {
  if (!avatar_codec_should_fit(source.c_str()))
    return source;
  (void)mkdir_tree(kCacheDirectory);
  const std::string cache = fitted_cache_path(source);
  if (avatar_codec_cache_valid(source.c_str(), cache.c_str()))
    return cache;
  const std::string key = fit_failure_key(source);
  if (!fit_pending(source) &&
      std::find(s_fit_failed.begin(), s_fit_failed.end(), key) ==
          s_fit_failed.end()) {
    s_fit_queue.push_back(source);
    start_next_fit();
  }
  return source;
}

bool can_play(const std::string &path) {
  struct stat info {};
  if (!file_info(path, info) ||
      static_cast<size_t>(info.st_size) > kMaxInspectedBytes)
    return false;
  for (const InspectedFile &known : s_inspected) {
    if (known.path == path && known.size == info.st_size &&
        known.mtime == info.st_mtime)
      return known.plays;
  }
  std::string bytes;
  if (!AniketosUI::ReadSmallFile(path, kMaxInspectedBytes, bytes))
    return false;
  const AvatarImage::Info picture = AvatarImage::Inspect(
      reinterpret_cast<const uint8_t *>(bytes.data()), bytes.size());
  const bool plays = GameIconUri::Plays(picture);
  if (s_inspected.size() >= kMaxBoxes)
    s_inspected.erase(s_inspected.begin());
  s_inspected.push_back({path, info.st_size, info.st_mtime, plays});
  return plays;
}

void release_box(TrackedBox &entry) {
  Reflect::Release(entry.action);
  Reflect::Release(entry.box);
}

template <typename Visit> void for_each_live_box(Visit visit) {
  for (auto it = s_boxes.begin(); it != s_boxes.end();) {
    MonoObject *box = Reflect::Target(it->box);
    if (!box) {
      release_box(*it);
      it = s_boxes.erase(it);
      continue;
    }
    visit(*it, box);
    ++it;
  }
}

TrackedBox *find_box(MonoObject *box) {
  TrackedBox *found = nullptr;
  for_each_live_box([&](TrackedBox &entry, MonoObject *live) {
    if (live == box)
      found = &entry;
  });
  return found;
}

void forget_box(MonoObject *box) {
  for_each_live_box([&](TrackedBox &entry, MonoObject *live) {
    if (live == box)
      entry.frames = -1;
  });
  s_boxes.erase(std::remove_if(s_boxes.begin(), s_boxes.end(),
                               [](TrackedBox &entry) {
                                 if (entry.frames >= 0)
                                   return false;
                                 release_box(entry);
                                 return true;
                               }),
                s_boxes.end());
}

TrackedBox &remember_box(MonoObject *box) {
  if (TrackedBox *found = find_box(box))
    return *found;
  if (s_boxes.size() >= kMaxBoxes) {
    release_box(s_boxes.front());
    s_boxes.erase(s_boxes.begin());
  }
  s_boxes.push_back({});
  Reflect::Hold(s_boxes.back().box, box);
  return s_boxes.back();
}

bool can_animate(const TrackedBox &self, const std::string &source,
                 const std::string &path) {
  int animated = 0;
  for (const TrackedBox &entry : s_boxes) {
    if (&entry != &self && entry.animated)
      ++animated;
  }
  return animated < kMaxAnimated && !fit_pending(source) && can_play(path);
}

void load_icon(TrackedBox &entry, MonoObject *box, MonoObject *action,
               MonoObject *option) {
  entry.path = resolved_icon_path(entry.source);
  entry.animated = can_animate(entry, entry.source, entry.path);
  entry.stage = entry.animated ? kTryAnimated : kTryStill;
  entry.frames = kVerifyFrames;
  entry.replayed = false;
  AccountAvatar::LoadImage(box, entry.path, action, option, entry.set_image,
                           entry.animated);
}

void load_fallback(TrackedBox &entry, MonoObject *box, MonoObject *action) {
  entry.frames = kVerifyFrames;
  if (entry.stage == kTryAnimated) {
    entry.stage = kTryStill;
    entry.animated = false;
    AccountAvatar::LoadImage(box, entry.path, action, nullptr, entry.set_image,
                             false);
    return;
  }
  entry.stage = kTrySystem;
  entry.frames = 0;
  if (log_once("failed|" + entry.source))
    notify("notify.vsh.game_icons.load_failed",
           AniketosUI::FileName(entry.source).c_str());
  AccountAvatar::LoadSystemImage(box, entry.uri, action, entry.set_image);
}

void verify_load(TrackedBox &entry, MonoObject *box) {
  int32_t status = -1;
  if (HomeScene::IsDisposed(box) ||
      !Reflect::Read(box, "get_CurrentLoadStatus", &status))
    return;
  if (status == 1) {
    load_fallback(entry, box, Reflect::Target(entry.action));
  } else if (status == 4 || status == 5) {
    entry.frames = kVerifyFrames;
  } else {
    entry.stage = kLoaded;
  }
}

void finish_fit() {
  if (!s_fit_done.load())
    return;
  const bool ok = s_fit_ok.load();
  s_fit_done.store(false);
  s_fit_running.store(false);
  if (!ok) {
    s_fit_failed.push_back(fit_failure_key(s_fit_source));
  } else if (g_settings.game_icons_enabled) {
    const std::string fitted_source = s_fit_source;
    for_each_live_box([&](TrackedBox &entry, MonoObject *box) {
      MonoObject *action = Reflect::Target(entry.action);
      if (entry.source == fitted_source && !HomeScene::IsDisposed(box) &&
          !(entry.action && !action))
        load_icon(entry, box, action, nullptr);
    });
  }
  start_next_fit();
}

bool is_on_screen(MonoObject *box, float width, float height) {
  int32_t x = 0;
  int32_t y = 0;
  if (!Reflect::Read(box, "get_ScreenX", &x) ||
      !Reflect::Read(box, "get_ScreenY", &y))
    return true;
  const float box_width = Reflect::FloatProperty(box, "get_Width");
  const float box_height = Reflect::FloatProperty(box, "get_Height");
  return x + box_width > 0 && y + box_height > 0 && x < width && y < height;
}

void update_playback() {
  const bool home = AniketosShell::HomeInSight();
  float width = 1920.0f;
  float height = 1080.0f;
  if (MonoObject *root = HomeScene::OwnRoot()) {
    Reflect::FloatProperty(root, "get_Width", &width);
    Reflect::FloatProperty(root, "get_Height", &height);
  }
  for_each_live_box([&](TrackedBox &entry, MonoObject *box) {
    if (!entry.animated || HomeScene::IsDisposed(box))
      return;
    int32_t state = -1;
    if (!Reflect::Read(box, "get_AnimationState", &state)) {
      if (log_once("state")) {
        X5Guard::Diag::Note(X5Guard::Diag::Kind::Method,
                            "UI3.ImageBox.get_AnimationState", false,
                            "animated icons not paused off screen",
                            "GameIcons");
      }
      return;
    }
    const bool want =
        home && HomeScene::Contains(box) && is_on_screen(box, width, height);
    if (state == kAnimationNone && entry.stage == kLoaded && !entry.replayed &&
        want) {
      entry.replayed = true;
      AccountAvatar::LoadImage(box, entry.path, nullptr, nullptr,
                               entry.set_image, true);
      return;
    }
    if (state == kAnimationPlaying && !want)
      (void)Reflect::Call(box, "Pause", 0);
    else if ((state == kAnimationPaused || state == kAnimationStopped) && want)
      (void)Reflect::Call(box, "Play", 0);
  });
}

}

std::string TitleIconPath(const std::string &title_id) {
  if (!g_settings.game_icons_enabled)
    return {};
  return icon_path_for(title_id);
}

std::string ScriptConfig() {
  std::string icons;
  std::vector<std::pair<std::string, std::string>> entries;
  if (g_settings.game_icons_enabled) {
    load_associations();
    for (const auto &association : s_associations) {
      const std::string path = icon_path_for_file(association.second);
      if (path.empty())
        continue;
      bool overridden = false;
      for (const auto &entry : entries) {
        if (entry.first == association.first) {
          overridden = true;
          break;
        }
      }
      if (!overridden)
        entries.emplace_back(association.first, path);
    }
    scan_icon_directory();
    for (const ScannedIcon &icon : s_icons) {
      bool overridden = false;
      for (const auto &[id, path] : entries) {
        if (id == icon.id) {
          overridden = true;
          break;
        }
      }
      if (!overridden)
        entries.emplace_back(icon.id, icon.path);
    }
  }
  for (const auto &[id, path] : entries)
    icons += (icons.empty() ? "" : ",") + JsString(id) + ":" + JsString(path);
  return std::string("{\"on\":") +
         (g_settings.game_icons_enabled ? "true" : "false") + ",\"icons\":{" +
         icons + "}}";
}

std::vector<IconFile> IconFiles(bool) {
  std::vector<IconFile> files;
  DIR *dir = opendir(kIconDirectory);
  if (!dir)
    return files;
  while (dirent *entry = readdir(dir)) {
    const std::string name = entry->d_name;
    if (!is_supported_icon_name(name))
      continue;
    const std::string path = std::string(kIconDirectory) + "/" + name;
    struct stat info {};
    if (!file_info(path, info))
      continue;
    files.push_back({name, path});
  }
  closedir(dir);
  std::sort(files.begin(), files.end(),
            [](const IconFile &a, const IconFile &b) {
              return a.name < b.name;
            });
  return files;
}

std::vector<GameEntry> Games(bool) {
  load_associations();
  std::vector<GameEntry> games;
  std::vector<std::string> ids;
  for (const char *path :
       {"/user/app", "/user/appmeta", "/user/appmeta/external",
        "/system_data/priv/appmeta",
        "/system_data/priv/appmeta/external"}) {
    DIR *dir = opendir(path);
    if (!dir)
      continue;
    while (dirent *entry = readdir(dir)) {
      const std::string id = entry->d_name;
      if (!AniketosShell::TitleInfo::Usable(id))
        continue;
      if (std::find(ids.begin(), ids.end(), id) == ids.end())
        ids.push_back(id);
    }
    closedir(dir);
  }
  std::sort(ids.begin(), ids.end());
  for (const std::string &id : ids) {
    GameEntry game;
    game.id = id;
    game.name = AniketosShell::TitleInfo::ReadName(id);
    if (game.name.empty())
      game.name = id;
    const std::string mapped = mapped_icon_path(id);
    if (!mapped.empty()) {
      game.icon = mapped;
      game.custom = true;
    } else {
      for (const std::string &path :
           {"/user/appmeta/" + id + "/icon0.png",
            "/user/appmeta/external/" + id + "/icon0.png",
            "/system_data/priv/appmeta/" + id + "/icon0.png",
            "/system_data/priv/appmeta/external/" + id + "/icon0.png",
            "/user/app/" + id + "/sce_sys/icon0.png"}) {
        struct stat info {};
        if (file_info(path, info)) {
          game.icon = path;
          break;
        }
      }
    }
    games.push_back(std::move(game));
  }
  std::sort(games.begin(), games.end(),
            [](const GameEntry &a, const GameEntry &b) {
              return a.name < b.name || (a.name == b.name && a.id < b.id);
            });
  return games;
}

bool SetGameIcon(const std::string &title_id, const std::string &file_name) {
  if (!AniketosShell::TitleInfo::Usable(title_id) ||
      !is_supported_icon_name(file_name))
    return false;
  if (icon_path_for_file(file_name).empty())
    return false;
  load_associations();
  for (auto &association : s_associations) {
    if (association.first == title_id) {
      association.second = file_name;
      return save_associations();
    }
  }
  s_associations.emplace_back(title_id, file_name);
  return save_associations();
}

bool RemoveGameIcon(const std::string &title_id) {
  load_associations();
  const auto removed =
      std::erase_if(s_associations, [&](const auto &association) {
        return association.first == title_id;
      });
  if (removed == 0)
    return true;
  return save_associations();
}

bool Load(MonoObject *box, MonoString *uri, MonoObject *action,
          MonoObject *option, bool set_image) {
  if (!g_settings.game_icons_enabled || !box || !uri)
    return false;
  const std::string text = Mono_to_String(uri);
  const std::string id = GameIconUri::TitleId(text);
  const std::string source = id.empty() ? std::string() : icon_path_for(id);
  if (source.empty()) {
    TrackedBox *entry =
        text.find("texture_app_fallback") != std::string::npos
            ? find_box(box)
            : nullptr;
    if (entry && (entry->stage == kTryAnimated || entry->stage == kTryStill)) {
      Reflect::Hold(entry->action, action);
      load_fallback(*entry, box, action);
      return true;
    }
    forget_box(box);
    return false;
  }
  TrackedBox &entry = remember_box(box);
  Reflect::Hold(entry.action, action);
  entry.uri = text;
  entry.source = source;
  entry.set_image = set_image;
  load_icon(entry, box, action, option);
  return true;
}

void Tick() {
  finish_fit();
  if (!g_settings.game_icons_enabled) {
    for (TrackedBox &entry : s_boxes)
      release_box(entry);
    s_boxes.clear();
    return;
  }
  for_each_live_box([](TrackedBox &entry, MonoObject *box) {
    if (entry.frames > 0 && --entry.frames == 0)
      verify_load(entry, box);
  });
  if (++s_playback_tick >= kPlaybackFrames) {
    s_playback_tick = 0;
    update_playback();
  }
}

}
