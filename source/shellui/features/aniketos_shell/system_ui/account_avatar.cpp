#include "aniketos_shell/system_ui/account_avatar.hpp"

#include "aniketos_shell/system_ui/avatar_codec.h"
#include "aniketos_shell/system_ui/avatar_image.hpp"
#include "aniketos_shell/system_ui/game_icons.hpp"
#include "aniketos_ui/home_scene.hpp"
#include "aniketos_ui/mono_reflect.hpp"
#include "aniketos_ui/small_file.hpp"
#include "hooked_funcs.hpp"
#include "x5guard/diag.hpp"

#include <aniketos/detour.h>
#include <aniketos/distribution.h>
#include <aniketos/fs.h>
#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <initializer_list>
#include <iterator>
#include <pthread.h>
#include <sys/stat.h>
#include <unistd.h>

namespace AccountAvatar {
namespace {

namespace Reflect = AniketosUI::Reflect;

constexpr const char *kAvatarsDirectory =
    ANIKETOS_DIST_USER_DATA_ROOT "/ShellUI/avatars";
constexpr const char *kCacheDirectory =
    ANIKETOS_DIST_USER_DATA_ROOT "/ShellUI/avatars/cache";
constexpr const char *kFaceUriPrefix = "profilecache:image/face/";
constexpr std::initializer_list<const char *> kPictureExtensions = {
    ".gif", ".webp", ".png", ".jpg", ".jpeg"};
constexpr std::initializer_list<const char *> kAnimatedExtensions = {
    ".gif", ".webp"};
constexpr std::initializer_list<const char *> kFittedExtensions = {".gif"};
constexpr size_t kMaxBoxes = 32;
constexpr size_t kMaxInspectedBytes = 8 * 1024 * 1024;
constexpr size_t kMaxNotifiedFailures = 128;
constexpr int kVerifyFrames = 30;
constexpr int kCacheRefreshFrames[] = {300, 900, 1800, 3600};
constexpr long long kMaxUserId = 0xFFFFFFFFLL;

using LoadAsyncFn = void (*)(MonoObject *box, MonoString *uri,
                             MonoObject *action, MonoObject *option,
                             bool set_image);
LoadAsyncFn s_load_async_original = nullptr;
MonoClass *s_image_box_class = nullptr;
MonoClass *s_image_options_class = nullptr;

enum class Stage { TryAnimated, TryStill, TrySystem, Loaded };

struct TrackedBox {
  uint32_t box = 0;
  uint32_t action = 0;
  std::string uri;
  std::string path;
  bool set_image = false;
  Stage stage = Stage::TryAnimated;
  int frames_left = 0;
};

std::vector<std::string> s_files;
size_t s_unsupported = 0;
bool s_scanned = false;
std::vector<TrackedBox> s_boxes;
std::vector<std::string> s_notified_failures;

int s_elapsed_frames = 0;
size_t s_cache_refresh_attempt = 0;
bool s_cache_refreshed = false;

struct FitJob {
  std::string source;
  std::string cache;
  unsigned long generation = 0;
};

FitJob s_fit_job;
std::string s_fit_requested_source;
std::string s_fit_requested_cache;
unsigned long s_fit_generation = 0;
unsigned long s_fit_failed_generation = 0;
time_t s_fit_failed_mtime = 0;
std::atomic<bool> s_fit_running{false};
std::atomic<bool> s_fit_done{false};
std::atomic<bool> s_fit_ok{false};

struct Inspected {
  std::string path;
  off_t size = -1;
  time_t mtime = 0;
  bool whole = false;
  AvatarImage::Info info;
};
Inspected s_inspected_file;

std::string to_lower(std::string text) {
  std::transform(
      text.begin(), text.end(), text.begin(),
      [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
  return text;
}

bool mark_failure_notified(const std::string &uri) {
  if (std::find(s_notified_failures.begin(), s_notified_failures.end(), uri) !=
      s_notified_failures.end())
    return false;
  if (s_notified_failures.size() >= kMaxNotifiedFailures)
    s_notified_failures.erase(s_notified_failures.begin());
  s_notified_failures.push_back(uri);
  return true;
}

bool has_extension(const std::string &name,
                   std::initializer_list<const char *> extensions) {
  const std::string folded = to_lower(name);
  for (const char *extension : extensions) {
    const size_t length = std::strlen(extension);
    if (folded.size() > length &&
        folded.compare(folded.size() - length, length, extension) == 0)
      return true;
  }
  return false;
}

bool is_nonempty_file(const std::string &path) {
  struct stat info {};
  return stat(path.c_str(), &info) == 0 && S_ISREG(info.st_mode) &&
         info.st_size > 0;
}

time_t modification_time(const std::string &path) {
  struct stat info {};
  return stat(path.c_str(), &info) == 0 ? info.st_mtime : 0;
}

uint32_t foreground_user_id() {
  int user = -1;
  return sceUserServiceGetForegroundUser(&user) == 0 && user > 0
             ? static_cast<uint32_t>(user)
             : 0;
}

uint32_t configured_user_id() {
  if (!g_settings.account_avatar_user.empty())
    return static_cast<uint32_t>(
        std::strtoul(g_settings.account_avatar_user.c_str(), nullptr, 0));
  return foreground_user_id();
}

uint32_t active_user_id() {
  const uint32_t configured = configured_user_id();
  const uint32_t foreground = foreground_user_id();
  if (configured && foreground && configured != foreground)
    return foreground;
  return configured;
}

bool is_own_face_uri(const std::string &uri) {
  if (uri.compare(0, std::strlen(kFaceUriPrefix), kFaceUriPrefix) != 0)
    return false;
  const std::string folded = to_lower(uri);
  size_t at = folded.find("userid=");
  size_t length = 7;
  if (at == std::string::npos) {
    at = folded.find("userid%3d");
    length = 9;
  }
  const uint32_t user = active_user_id();
  if (at == std::string::npos)
    return false;
  const long long id = std::strtoll(uri.c_str() + at + length, nullptr, 0);
  return id > 0 && id <= kMaxUserId && user == static_cast<uint32_t>(id);
}

std::string chosen_avatar_path() {
  const std::string &path = g_settings.account_avatar_path;
  if (!g_settings.account_avatar_enabled || path.empty() ||
      !has_extension(path, kPictureExtensions) || !is_nonempty_file(path) ||
      access(path.c_str(), R_OK) != 0)
    return {};
  return path;
}

const Inspected &inspect_file(const std::string &path) {
  struct stat info {};
  if (stat(path.c_str(), &info) != 0)
    info.st_size = -1;
  if (path == s_inspected_file.path &&
      info.st_size == s_inspected_file.size &&
      info.st_mtime == s_inspected_file.mtime)
    return s_inspected_file;
  s_inspected_file = {};
  s_inspected_file.path = path;
  s_inspected_file.size = info.st_size;
  s_inspected_file.mtime = info.st_mtime;
  std::string bytes;
  if (info.st_size > 0 &&
      AniketosUI::ReadSmallFile(
          path, std::min(static_cast<size_t>(info.st_size), kMaxInspectedBytes),
          bytes)) {
    s_inspected_file.whole = bytes.size() == static_cast<size_t>(info.st_size);
    s_inspected_file.info = AvatarImage::Inspect(
        reinterpret_cast<const uint8_t *>(bytes.data()), bytes.size());
  }
  return s_inspected_file;
}

bool loads_as_is(const Inspected &file) {
  return AvatarImage::LoadsAsIs(file.info, file.whole);
}

bool needs_fit(const Inspected &file) {
  return has_extension(file.path, kFittedExtensions) &&
         file.info.format == AvatarImage::Format::Gif &&
         (avatar_codec_should_fit(file.path.c_str()) || !loads_as_is(file));
}

void report_chosen_avatar() {
  const std::string path = chosen_avatar_path();
  if (path.empty())
    return;
  const Inspected &file = inspect_file(path);
  const AvatarImage::Info &info = file.info;
  const std::string name = AniketosUI::FileName(path);
  const AvatarImage::Problem problem = AvatarImage::Check(info);
  if (problem == AvatarImage::Problem::NotPicture)
    notify("notify.vsh.account_avatar.not_picture", name.c_str());
  else if (needs_fit(file) || loads_as_is(file))
    return;
  else if (problem == AvatarImage::Problem::TooManyFrames)
    notify("notify.vsh.account_avatar.too_many_frames", name.c_str(),
           info.frames);
  else
    notify("notify.vsh.account_avatar.too_large", name.c_str(), info.width,
           info.height);
}

std::string fitted_cache_path(const std::string &source) {
  const std::string name = AniketosUI::FileName(source);
  const size_t dot = name.rfind('.');
  const std::string stem =
      dot == std::string::npos ? name : name.substr(0, dot);
  return std::string(kCacheDirectory) + "/" + stem + "_fit.gif";
}

void *fit_worker_main(void *) {
  const std::string source = s_fit_job.source;
  const std::string cache = s_fit_job.cache;
  char error[256] = {};
  const int result = avatar_codec_fit(source.c_str(), cache.c_str(), error,
                                      sizeof(error));
  s_fit_ok.store(result == 0);
  s_fit_done.store(true);
  return nullptr;
}

void start_fit() {
  pthread_t thread{};
  s_fit_job.source = s_fit_requested_source;
  s_fit_job.cache = s_fit_requested_cache;
  s_fit_job.generation = s_fit_generation;
  s_fit_done.store(false);
  s_fit_ok.store(false);
  s_fit_running.store(true);
  if (pthread_create(&thread, nullptr, fit_worker_main, nullptr) != 0) {
    s_fit_running.store(false);
    s_fit_done.store(false);
    return;
  }
  pthread_detach(thread);
}

void request_fit(const std::string &source, const std::string &cache) {
  if (source != s_fit_requested_source || cache != s_fit_requested_cache) {
    s_fit_requested_source = source;
    s_fit_requested_cache = cache;
    ++s_fit_generation;
  }
  if (s_fit_running.load() ||
      (s_fit_failed_generation == s_fit_generation &&
       s_fit_failed_mtime == modification_time(source)))
    return;
  start_fit();
}

std::string effective_avatar_path() {
  const std::string source = chosen_avatar_path();
  if (source.empty() || !needs_fit(inspect_file(source)))
    return source;
  (void)mkdir_tree(kCacheDirectory);
  const std::string cache = fitted_cache_path(source);
  if (avatar_codec_cache_valid(source.c_str(), cache.c_str()))
    return cache;
  request_fit(source, cache);
  return source;
}

bool plays_animated(const std::string &path) {
  if (!has_extension(path, kAnimatedExtensions))
    return false;
  if (path != s_inspected_file.path)
    return true;
  return loads_as_is(s_inspected_file) &&
         !(s_fit_running.load() && path == s_fit_requested_source);
}

void consume_fit() {
  if (!s_fit_done.load())
    return;
  const bool ok = s_fit_ok.load();
  s_fit_done.store(false);
  s_fit_running.store(false);
  if (s_fit_job.generation != s_fit_generation) {
    if (!s_fit_requested_source.empty())
      start_fit();
    return;
  }
  if (ok) {
    if (avatar_codec_cache_valid(s_fit_job.source.c_str(),
                                 s_fit_job.cache.c_str()))
      Refresh();
    return;
  }
  s_fit_failed_generation = s_fit_generation;
  s_fit_failed_mtime = modification_time(s_fit_job.source);
  if (s_fit_job.source != chosen_avatar_path())
    return;
  if (loads_as_is(inspect_file(s_fit_job.source)))
    Refresh();
  else
    notify("notify.vsh.account_avatar.shown_still",
           AniketosUI::FileName(s_fit_job.source).c_str());
}

void release_box(TrackedBox &entry) {
  Reflect::Release(entry.action);
  Reflect::Release(entry.box);
}

TrackedBox *find_tracked_box(MonoObject *box) {
  for (auto it = s_boxes.begin(); it != s_boxes.end();) {
    MonoObject *known = Reflect::Target(it->box);
    if (!known) {
      release_box(*it);
      it = s_boxes.erase(it);
      continue;
    }
    if (known == box)
      return &*it;
    ++it;
  }
  return nullptr;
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

TrackedBox &remember_box(MonoObject *box) {
  if (TrackedBox *found = find_tracked_box(box))
    return *found;
  if (s_boxes.size() >= kMaxBoxes) {
    release_box(s_boxes.front());
    s_boxes.erase(s_boxes.begin());
  }
  s_boxes.push_back({});
  TrackedBox &entry = s_boxes.back();
  Reflect::Hold(entry.box, box);
  return entry;
}

void forget_box(MonoObject *box) {
  if (!box)
    return;
  for (auto it = s_boxes.begin(); it != s_boxes.end();) {
    MonoObject *known = Reflect::Target(it->box);
    if (!known || known == box) {
      release_box(*it);
      it = s_boxes.erase(it);
      continue;
    }
    ++it;
  }
}

void configure_image_options(MonoObject *option, bool animated) {
  Set_Property(s_image_options_class, option, "IsAnimatedImage", animated);
  Set_Property(s_image_options_class, option, "AnimationDecodeMode",
               animated ? 1 : 0);
}

MonoObject *create_image_options(bool animated) {
  MonoObject *option = New_Object(s_image_options_class);
  if (!option)
    return nullptr;
  mono_runtime_object_init(option);
  configure_image_options(option, animated);
  return option;
}

void keep_playing(MonoObject *box) {
  Set_Property(s_image_box_class, box, "Loop", true);
  Set_Property(s_image_box_class, box, "Autoplay", true);
}

void call_load_async(MonoObject *box, const std::string &uri,
                     MonoObject *action, MonoObject *option, bool set_image,
                     bool play) {
  if (!box || !s_load_async_original)
    return;
  if (play)
    keep_playing(box);
  MonoString *managed = mono_string_new(mono_domain_get(), uri.c_str());
  s_load_async_original(box, managed, action, option, set_image);
  if (play)
    keep_playing(box);
}

MonoClass *class_declaring_property(const char *name) {
  if (!s_image_box_class || !mono_class_get_property_from_name)
    return nullptr;
  for (MonoClass *klass = s_image_box_class; klass;
       klass = mono_class_get_parent(klass))
    if (mono_class_get_property_from_name(klass, name))
      return klass;
  return nullptr;
}

void play_without_autoplay(MonoObject *box) {
  static const bool s_has_autoplay =
      class_declaring_property("Autoplay") != nullptr;
  if (s_has_autoplay || !box)
    return;
  X5Guard::Diag::Scope scope("AccountAvatar");
  Set_Property(s_image_box_class, box, "Loop", true);
  (void)Reflect::Call(box, "Play", 0);
}

enum class LoadState { Ok, Pending, Failed };

LoadState load_state(MonoObject *box) {
  static MonoClass *s_load_class =
      class_declaring_property("IsLoadSuccessful");
  static MonoClassField *s_completed_field =
      s_load_class && mono_class_get_field_from_name && mono_field_get_value
          ? mono_class_get_field_from_name(s_load_class, "isLoadCompleted")
          : nullptr;
  if (!box || !s_completed_field ||
      Get_Property<bool>(s_load_class, box, "IsLoadSuccessful"))
    return LoadState::Ok;
  alignas(8) uint8_t completed[8]{};
  mono_field_get_value(box, s_completed_field, completed);
  return completed[0] ? LoadState::Failed : LoadState::Pending;
}

void verify_box(TrackedBox &entry, MonoObject *box) {
  entry.frames_left = 0;
  if (AniketosUI::HomeScene::IsDisposed(box))
    return;
  const LoadState load = load_state(box);
  if (load == LoadState::Pending) {
    entry.frames_left = kVerifyFrames;
    return;
  }
  if (load == LoadState::Ok) {
    if (entry.stage == Stage::TryAnimated)
      play_without_autoplay(box);
    entry.stage = Stage::Loaded;
    return;
  }
  MonoObject *action = Reflect::Target(entry.action);
  if (entry.stage == Stage::TryAnimated) {
    entry.stage = Stage::TryStill;
    entry.frames_left = kVerifyFrames;
    call_load_async(box, entry.path, action, create_image_options(false),
                    entry.set_image, false);
  } else if (entry.stage == Stage::TryStill) {
    entry.stage = Stage::TrySystem;
    entry.frames_left = kVerifyFrames;
    call_load_async(box, entry.uri, action, nullptr, entry.set_image, false);
  } else if (entry.stage == Stage::TrySystem &&
             mark_failure_notified(entry.uri)) {
    notify("notify.vsh.account_avatar.load_failed",
           AniketosUI::FileName(entry.path).c_str());
  }
}

void load_async_hook(MonoObject *box, MonoString *uri, MonoObject *action,
                     MonoObject *option, bool set_image) {
  if (!box) {
    s_load_async_original(box, uri, action, option, set_image);
    return;
  }
  if (GameIcons::Load(box, uri, action, option, set_image)) {
    forget_box(box);
    return;
  }
  if (!g_settings.account_avatar_enabled) {
    forget_box(box);
    s_load_async_original(box, uri, action, option, set_image);
    return;
  }
  const std::string text = Mono_to_String(uri);
  if (!is_own_face_uri(text)) {
    forget_box(box);
    s_load_async_original(box, uri, action, option, set_image);
    return;
  }
  const std::string path = effective_avatar_path();
  if (path.empty()) {
    forget_box(box);
    s_load_async_original(box, uri, action, option, set_image);
    return;
  }
  const bool animated = plays_animated(path);
  TrackedBox &entry = remember_box(box);
  Reflect::Hold(entry.action, action);
  entry.uri = text;
  entry.path = path;
  entry.set_image = set_image;
  entry.stage = animated ? Stage::TryAnimated : Stage::TryStill;
  entry.frames_left = kVerifyFrames;
  if (option)
    configure_image_options(option, animated);
  else
    option = create_image_options(animated);
  call_load_async(box, path, action, option, set_image, true);
}

bool refresh_cache() {
  const int user = static_cast<int>(configured_user_id());
  static MonoMethod *s_refresh_method = nullptr;
  if (!s_refresh_method) {
    MonoImage *image = getDLLimage("Sce.Vsh.ProfileCache.dll");
    MonoClass *utilities =
        image ? mono_class_from_name(image, "Sce.Vsh.ProfileCache", "Utilities")
              : nullptr;
    s_refresh_method =
        utilities
            ? mono_class_get_method_from_name(utilities, "RefreshCache", 1)
            : nullptr;
    X5Guard::Diag::Note(X5Guard::Diag::Kind::Method,
                        "Sce.Vsh.ProfileCache.Utilities.RefreshCache/1",
                        s_refresh_method != nullptr,
                        !image      ? "Sce.Vsh.ProfileCache.dll not loaded"
                        : !utilities ? "Utilities class missing"
                                     : "",
                        "AccountAvatar");
  }
  if (!s_refresh_method || user <= 0)
    return false;
  int argument = user;
  void *arguments[1] = {&argument};
  MonoObject *exception = nullptr;
  mono_runtime_invoke(s_refresh_method, nullptr, arguments, &exception);
  return exception == nullptr;
}

}

void Install(MonoImage *pui) {
  X5Guard::Diag::Scope scope("AccountAvatar");
  if (s_load_async_original)
    return;
  if (!pui) {
    X5Guard::Diag::FeatureOff("AccountAvatar",
                              "Sce.PlayStation.PUI image missing");
    return;
  }
  s_image_box_class =
      mono_class_from_name(pui, "Sce.PlayStation.PUI.UI3", "ImageBox");
  s_image_options_class =
      mono_class_from_name(pui, "Sce.PlayStation.PUI", "ImageOptions");
  X5Guard::Diag::Note(X5Guard::Diag::Kind::Class,
                      "Sce.PlayStation.PUI.UI3.ImageBox",
                      s_image_box_class != nullptr);
  X5Guard::Diag::Note(X5Guard::Diag::Kind::Class,
                      "Sce.PlayStation.PUI.ImageOptions",
                      s_image_options_class != nullptr);
  const uint64_t address =
      s_image_box_class
          ? Get_Address_of_Method(pui, s_image_box_class, "LoadAsync", 4)
          : 0;
  const bool installed =
      address && s_image_options_class &&
      InstallDetour(address, reinterpret_cast<void *>(&load_async_hook),
                    reinterpret_cast<void **>(&s_load_async_original));
  if (!installed) {
    const char *reason =
        !address ? "ImageBox.LoadAsync/4 not found"
        : !s_image_options_class ? "ImageOptions class missing"
                                 : "ImageBox.LoadAsync/4 not hooked";
    s_load_async_original = nullptr;
    s_image_box_class = nullptr;
    s_image_options_class = nullptr;
    X5Guard::Diag::FeatureOff("AccountAvatar", reason);
  }
}

const std::vector<std::string> &Files(bool rescan) {
  if (s_scanned && !rescan)
    return s_files;
  (void)mkdir_tree(kAvatarsDirectory);
  s_files.clear();
  s_unsupported = 0;
  if (DIR *handle = opendir(kAvatarsDirectory)) {
    while (dirent *entry = readdir(handle)) {
      const std::string path =
          std::string(kAvatarsDirectory) + "/" + entry->d_name;
      if (entry->d_name[0] == '.' || !is_nonempty_file(path))
        continue;
      if (has_extension(entry->d_name, kPictureExtensions))
        s_files.push_back(path);
      else
        ++s_unsupported;
    }
    closedir(handle);
  }
  std::sort(s_files.begin(), s_files.end(),
            [](const std::string &left, const std::string &right) {
              return to_lower(AniketosUI::FileName(left)) <
                     to_lower(AniketosUI::FileName(right));
            });
  s_scanned = true;
  return s_files;
}

size_t Unsupported() { return s_unsupported; }

void Tick() {
  consume_fit();
  if (s_elapsed_frames < 3601)
    ++s_elapsed_frames;
  if (!s_cache_refreshed && s_load_async_original &&
      !chosen_avatar_path().empty() &&
      s_cache_refresh_attempt < std::size(kCacheRefreshFrames) &&
      s_elapsed_frames >= kCacheRefreshFrames[s_cache_refresh_attempt]) {
    if (refresh_cache())
      s_cache_refreshed = true;
    else
      ++s_cache_refresh_attempt;
  }
  for_each_live_box([](TrackedBox &entry, MonoObject *box) {
    if (entry.frames_left > 0 && --entry.frames_left == 0)
      verify_box(entry, box);
  });
}

std::string SignedInUser() {
  const uint32_t user = foreground_user_id();
  if (!user)
    return {};
  char text[16];
  std::snprintf(text, sizeof(text), "0x%08X", static_cast<unsigned>(user));
  return text;
}

void Refresh() {
  if (!s_load_async_original)
    return;
  report_chosen_avatar();
  const std::string path = effective_avatar_path();
  const bool animated = plays_animated(path);
  for_each_live_box([&](TrackedBox &entry, MonoObject *box) {
    if (AniketosUI::HomeScene::IsDisposed(box))
      return;
    MonoObject *action = Reflect::Target(entry.action);
    if (entry.action && !action)
      return;
    entry.frames_left = kVerifyFrames;
    if (path.empty()) {
      entry.stage = Stage::TrySystem;
      call_load_async(box, entry.uri, action, nullptr, entry.set_image, false);
    } else {
      entry.path = path;
      entry.stage = animated ? Stage::TryAnimated : Stage::TryStill;
      call_load_async(box, path, action, create_image_options(animated),
                      entry.set_image, animated);
    }
  });
  if (!path.empty() && refresh_cache())
    s_cache_refreshed = true;
}

std::string ChosenFile() { return chosen_avatar_path(); }

std::string SystemPicture() {
  const int user = static_cast<int>(foreground_user_id());
  if (user > 0) {
    char direct[64];
    std::snprintf(
        direct, sizeof(direct),
        "/system_data/priv/cache/profile/0x%08X/avatar.png",
        static_cast<unsigned>(user));
    if (is_nonempty_file(direct))
      return direct;
  }
  static MonoMethod *s_cache_dir_method = nullptr;
  if (!s_cache_dir_method) {
    MonoImage *image = getDLLimage("Sce.Vsh.ProfileCache.dll");
    MonoClass *files =
        image ? mono_class_from_name(image, "Sce.Vsh.ProfileCache",
                                     "FileCommonUtility")
              : nullptr;
    s_cache_dir_method =
        files ? mono_class_get_method_from_name(files, "GetCacheDirectory", 1)
              : nullptr;
  }
  if (!s_cache_dir_method || user <= 0)
    return {};
  int argument = user;
  void *arguments[1] = {&argument};
  MonoObject *exception = nullptr;
  MonoObject *folder =
      mono_runtime_invoke(s_cache_dir_method, nullptr, arguments, &exception);
  if (exception || !folder)
    return {};
  std::string path = Mono_to_String(reinterpret_cast<MonoString *>(folder));
  if (path.empty())
    return {};
  if (path.back() != '/')
    path += '/';
  path += "avatar.png";
  if (!is_nonempty_file(path))
    return {};
  return path;
}

void LoadImage(MonoObject *box, const std::string &uri, MonoObject *action,
               MonoObject *option, bool set_image, bool animated) {
  if (!s_load_async_original)
    return;
  if (option)
    configure_image_options(option, animated);
  else
    option = create_image_options(animated);
  if (animated)
    Set_Property(s_image_options_class, option, "AnimationDecodeMode", 2);
  call_load_async(box, uri, action, option, set_image, animated);
}

void LoadSystemImage(MonoObject *box, const std::string &uri,
                     MonoObject *action, bool set_image) {
  call_load_async(box, uri, action, nullptr, set_image, false);
}

}

extern "C" int avatar_codec_decode_fits(const unsigned char *data,
                                        size_t size) {
  return AvatarImage::DecodeFits(AvatarImage::Inspect(data, size));
}
