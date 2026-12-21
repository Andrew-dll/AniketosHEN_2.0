#include "aniketos_shell/home/home_video.hpp"
#include "home_video_internal.hpp"

#include "aniketos_theme/customization.hpp"
#include "aniketos_ui/monotonic_clock.hpp"
#include "aniketos_ui/small_file.hpp"
#include "hooked_funcs.hpp"
#include "x5guard/diag.hpp"

#include <aniketos/fs.h>
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <limits>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace HomeVideo {

int frame_count = 0;
bool slow_tick = false;

namespace {

constexpr const char *kVideoDirectory =
    ANIKETOS_DIST_USER_DATA_ROOT "/ShellUI/videos";
constexpr const char *kUsbVideoDirectory = "/mnt/usb%d/" ANIKETOS_DIST_DIR_NAME
                                           "/videos";
constexpr int kUsbSlots = 8;
constexpr std::initializer_list<const char *> kVideoExtensions = {".mp4",
                                                                  ".m4v"};
constexpr const char *kPending =
    ANIKETOS_DIST_USER_DATA_ROOT "/home_video_pending";
constexpr const char *kWidgetName = "id_aniketos_home_video";
constexpr int kReleaseAfterChecks = 40;

enum class State { Idle, Waiting, Playing, Failed, Off, Hidden };
State s_state = State::Idle;
uint32_t s_player = 0;
uint32_t s_view = 0;
int s_retry_at = 0;
int s_failures = 0;
int s_played_checks = 0;
int s_start_checks = 0;
int s_hidden_checks = 0;
int32_t s_last_status = -1;
std::string s_current;
bool s_current_uhd = false;
uint64_t s_resume_at = 0;
uint64_t s_last_position = 0;
bool s_sound_applied = false;
int s_volume_applied = -1;
std::vector<std::string> s_videos;
bool s_videos_scanned = false;
int s_scanned_frame = 0;
int32_t s_status_error = -1;
int32_t s_status_playing = -1;
int32_t s_status_at_end = -1;
int32_t s_status_stopped = -1;
int32_t s_status_paused = -1;
int s_paused_checks = 0;
std::string s_random_choice;
std::vector<std::string> s_random_bag;
size_t s_random_cursor = 0;
uint64_t s_random_signature = 0;
std::vector<std::string> s_failed_random;
uint64_t s_visible_ms = 0;
uint64_t s_visible_at_ms = 0;
bool s_switch_pending = false;
bool s_hold_black = false;

int pending_starts() {
  char text[8] = "";
  const int fd = open(kPending, O_RDONLY);
  if (fd < 0)
    return 0;
  const ssize_t got = read(fd, text, sizeof(text) - 1);
  close(fd);
  return got > 0 ? std::max(1, std::atoi(text)) : 1;
}

void mark_pending() {
  char text[8];
  const int length =
      std::snprintf(text, sizeof(text), "%d", pending_starts() + 1);
  if (length <= 0 || length >= static_cast<int>(sizeof(text)))
    return;
  const int fd = open(kPending, O_WRONLY | O_CREAT | O_TRUNC, 0644);
  if (fd < 0)
    return;
  (void)!write(fd, text, static_cast<size_t>(length));
  close(fd);
}

void teardown() {
  MonoObject *view = Reflect::Target(s_view);
  MonoObject *player = Reflect::Target(s_player);
  if (view && !HomeScene::IsDisposed(view)) {
    bool dispose_player = false;
    void *arguments[1] = {&dispose_player};
    call(view, "ReleasePlayer", 1, arguments);
    remove_widget(view);
  }
  invoke(player, Reflect::MethodOf(player, "Dispose", 0), nullptr);
  Reflect::Release(s_view);
  Reflect::Release(s_player);
  s_last_status = -1;
  s_hidden_checks = 0;
  s_paused_checks = 0;
}

void reset_playback() {
  teardown();
  unlink(kPending);
  s_failures = 0;
  s_current.clear();
  s_current_uhd = false;
  s_resume_at = 0;
  s_last_position = 0;
  s_state = State::Idle;
}

void rebuild_soon() {
  s_resume_at = s_last_position;
  teardown();
  s_state = State::Waiting;
  s_retry_at = frame_count + 30;
}

uint64_t player_position(MonoObject *player) {
  MonoObject *value = nullptr;
  if (!call(player, "GetPosition", 0, nullptr, &value) || !value)
    return 0;
  return *static_cast<uint64_t *>(mono_object_unbox(value));
}

int32_t player_status(MonoObject *player) {
  MonoObject *value = nullptr;
  if (!call(player, "GetPlayerStatus", 0, nullptr, &value) || !value)
    return -1;
  return *static_cast<int32_t *>(mono_object_unbox(value));
}

bool mp4_video_size(const char *path, int *width, int *height) {
  const int fd = open(path, O_RDONLY);
  if (fd < 0)
    return false;
  bool found = false;
  off_t at = 0;
  for (int boxes = 0; boxes < 64 && !found; ++boxes) {
    unsigned char header[16];
    if (pread(fd, header, 8, at) != 8)
      break;
    uint64_t size = (static_cast<uint64_t>(header[0]) << 24) |
                    (static_cast<uint64_t>(header[1]) << 16) |
                    (static_cast<uint64_t>(header[2]) << 8) | header[3];
    off_t body = at + 8;
    if (size == 1) {
      if (pread(fd, header + 8, 8, at + 8) != 8)
        break;
      size = 0;
      for (int i = 8; i < 16; ++i)
        size = (size << 8) | header[i];
      body = at + 16;
    }
    const uint64_t header_size = static_cast<uint64_t>(body - at);
    if (size < header_size)
      break;
    if (std::memcmp(header + 4, "moov", 4) == 0) {
      const size_t length = static_cast<size_t>(
          std::min<uint64_t>(size - header_size, 16u << 20));
      std::vector<unsigned char> moov(length);
      if (pread(fd, moov.data(), length, body) == static_cast<ssize_t>(length)) {
        for (size_t i = 0; i + 32 <= length && !found; ++i) {
          if (std::memcmp(&moov[i], "avc1", 4) != 0 &&
              std::memcmp(&moov[i], "hvc1", 4) != 0 &&
              std::memcmp(&moov[i], "hev1", 4) != 0)
            continue;
          *width = (moov[i + 28] << 8) | moov[i + 29];
          *height = (moov[i + 30] << 8) | moov[i + 31];
          found = *width > 0 && *height > 0;
        }
      }
      break;
    }
    if (size > static_cast<uint64_t>(std::numeric_limits<off_t>::max() - at))
      break;
    at += static_cast<off_t>(size);
  }
  close(fd);
  return found;
}

void set_option(MonoObject *options, MonoClass *player_class,
                const char *field_name, const char *type_name,
                const char *member) {
  MonoClassField *field = mono_class_get_field_from_name(
      mono_object_get_class(options), field_name);
  int32_t value = 0;
  if (field && Reflect::EnumValue(Reflect::NestedClass(player_class, type_name),
                                  member, &value))
    mono_field_set_value(options, field, &value);
  else
    X5Guard::Diag::Note(X5Guard::Diag::Kind::Field,
                        "VideoPlayer.CreateOptionParam option", false,
                        std::string(field_name) + "=" + member +
                            (field ? ": enum member missing" : ": no field"));
}

void apply_sound(MonoObject *player, bool sound) {
  int32_t volume = std::clamp(g_settings.home_video_volume, 0, 100);
  bool muted = !sound || volume == 0;
  void *arguments[1] = {&muted};
  call(player, "SetIsMuted", 1, arguments);
  call(player, "SetBGMSuppressionDisabled", 1, arguments);
  if (!muted) {
    void *volume_arguments[1] = {&volume};
    call(player, "SetVolume", 1, volume_arguments);
  }
  s_sound_applied = sound;
  s_volume_applied = volume;
}

bool build(MonoObject *root) {
  MonoImage *video_image = getDLLimage("Sce.Vsh.VideoPlayer.dll");
  MonoClass *player_class =
      video_image
          ? mono_class_from_name(video_image, "Sce.Vsh.Video", "VideoPlayer")
          : nullptr;
  MonoClass *view_class = ui3_class("VideoView");
  MonoClass *create_class =
      Reflect::NestedClass(player_class, "CreateOptionParam");
  MonoClass *play_class = Reflect::NestedClass(view_class, "PlayOptionParam");
  X5Guard::Diag::Note(X5Guard::Diag::Kind::Class, "Sce.Vsh.Video.VideoPlayer",
                      player_class != nullptr,
                      video_image ? "" : "Sce.Vsh.VideoPlayer.dll not loaded");
  if (!create_class || !play_class)
    return false;
  MonoMethod *player_ctor =
      overload_of(player_class, ".ctor", 1, "CreateOptionParam");
  MonoMethod *view_ctor = overload_of(view_class, ".ctor", 1, "PlayOptionParam");
  MonoClassField *uri_field =
      mono_class_get_field_from_name(create_class, "uri");
  X5Guard::Diag::Note(X5Guard::Diag::Kind::Field,
                      "VideoPlayer.CreateOptionParam.uri", uri_field != nullptr);
  if (!player_ctor || !view_ctor || !uri_field)
    return false;
  MonoClass *status_class =
      Reflect::NestedClass(player_class, "PlayerStateType");
  Reflect::EnumValue(status_class, "ErrorOccured", &s_status_error);
  Reflect::EnumValue(status_class, "Playing", &s_status_playing);
  Reflect::EnumValue(status_class, "PausedAtEnd", &s_status_at_end);
  Reflect::EnumValue(status_class, "Stopped", &s_status_stopped);
  Reflect::EnumValue(status_class, "Paused", &s_status_paused);

  char uri[96];
  std::snprintf(uri, sizeof(uri), "http://127.0.0.1:%d/home_bg.mp4",
                server_port());
  MonoObject *create = make(create_class);
  MonoObject *play = make(play_class);
  if (!create || !play)
    return false;
  mono_field_set_value(create, uri_field,
                       mono_string_new(mono_domain_get(), uri));
  set_option(create, player_class, "createMode", "CreateMode",
             "CreateModeForPlayback");
  set_option(create, player_class, "frameBufferSize", "FrameBufferSizeType",
             "Size1920x1080");
  set_option(create, player_class, "coreResourceType", "CoreResourceType",
             s_current_uhd ? "UHD" : "FullHD");
  set_option(create, player_class, "behaviorTypeOnInactive",
             "BehaviorTypeOnInactive", "Pause");
  set_option(create, player_class, "behaviorTypeOnActive",
             "BehaviorTypeOnActive", "Play");

  MonoObject *player = mono_object_new(mono_domain_get(), player_class);
  if (!player)
    return false;
  s_player = mono_gchandle_new(player, 1);
  void *create_arguments[1] = {create};
  bool start = true;
  void *init_arguments[1] = {&start};
  if (!invoke(player, player_ctor, create_arguments) ||
      !call(player, "Init", 1, init_arguments))
    return false;

  MonoObject *view = mono_object_new(mono_domain_get(), view_class);
  if (!view)
    return false;
  s_view = mono_gchandle_new(view, 1);
  void *view_arguments[1] = {play};
  if (!invoke(view, view_ctor, view_arguments))
    return false;

  const ScreenSize size = size_of(root);
  if (!prepare_layer(view, size, kWidgetName, "AspectOutside"))
    return false;

  bool yes = true;
  void *set_player_arguments[2] = {player, &yes};
  void *yes_arguments[1] = {&yes};
  if (!call(view, "SetPlayer", 2, set_player_arguments))
    return false;
  call(player, "SetLoop", 1, yes_arguments);
  apply_sound(player, g_settings.home_video_sound);
  uint64_t position = s_resume_at;
  s_resume_at = 0;
  s_last_position = position;
  void *position_arguments[1] = {&position};
  if (!put_first(root, view) ||
      !(position ? call(view, "Play", 1, position_arguments)
                 : call(view, "Play", 0)))
    return false;
  return true;
}

void release_player() {
  s_resume_at = s_last_position;
  teardown();
  unlink(kPending);
  s_state = State::Hidden;
}

bool decoder_held() {
  return s_current_uhd && sceSystemServiceGetAppIdOfRunningBigApp &&
         sceSystemServiceGetAppIdOfRunningBigApp() >= 0;
}

bool random_failed(const std::string &path) {
  return std::find(s_failed_random.begin(), s_failed_random.end(), path) !=
         s_failed_random.end();
}

uint64_t random_signature(const std::vector<std::string> &files) {
  uint64_t hash = 1469598103934665603ull;
  for (const std::string &path : files) {
    for (const unsigned char c : path) {
      hash ^= c;
      hash *= 1099511628211ull;
    }
    hash ^= 0xff;
    hash *= 1099511628211ull;
  }
  return hash;
}

void shuffle_random_bag(std::vector<std::string> &files) {
  uint64_t state = AniketosUI::MonotonicMs() ^
                   (static_cast<uint64_t>(frame_count) * 0x9e3779b97f4a7c15ull);
  for (size_t i = files.size(); i > 1; --i) {
    state = state * 6364136223846793005ull + 1442695040888963407ull;
    const size_t pick = static_cast<size_t>((state >> 32) % i);
    std::swap(files[i - 1], files[pick]);
  }
}

std::string pick_random_video(const std::string &avoid) {
  std::vector<std::string> files;
  files.reserve(s_videos.size());
  for (const std::string &path : s_videos)
    if (!random_failed(path) && if_exists(path.c_str()))
      files.push_back(path);
  if (files.empty())
    return {};
  const uint64_t signature = random_signature(files);
  if (signature != s_random_signature) {
    s_random_signature = signature;
    s_random_bag = files;
    shuffle_random_bag(s_random_bag);
    s_random_cursor = 0;
  }
  if (s_random_cursor >= s_random_bag.size()) {
    shuffle_random_bag(s_random_bag);
    s_random_cursor = 0;
  }
  if (s_random_bag.size() > 1 && s_random_bag[s_random_cursor] == avoid) {
    const size_t other = (s_random_cursor + 1) % s_random_bag.size();
    std::swap(s_random_bag[s_random_cursor], s_random_bag[other]);
  }
  return s_random_bag[s_random_cursor++];
}

void fail(const char *why) {
  teardown();
  s_resume_at = 0;
  s_last_position = 0;
  unlink(kPending);
  s_switch_pending = false;
  s_hold_black = false;
  fade_to_black(false);
  if (g_settings.home_video_random) {
    if (!s_current.empty() && !random_failed(s_current))
      s_failed_random.push_back(s_current);
    s_random_choice.clear();
    s_current.clear();
    s_visible_ms = 0;
    s_visible_at_ms = 0;
    s_random_choice = pick_random_video("");
    if (s_random_choice.empty()) {
      s_state = State::Failed;
      X5Guard::Diag::FeatureOff("HomeVideo",
                                std::string(why) + " (all videos failed)");
      return;
    }
    s_failures = 0;
    s_state = State::Idle;
    s_retry_at = frame_count + 60;
    return;
  }
  ++s_failures;
  if (s_failures >= 5) {
    s_state = State::Failed;
    X5Guard::Diag::FeatureOff("HomeVideo",
                              std::string(why) + " (5 failures)");
    return;
  }
  s_state = State::Waiting;
  s_retry_at = frame_count + 300 * s_failures;
}

void watch(MonoObject *root) {
  MonoObject *view = Reflect::Target(s_view);
  MonoObject *player = Reflect::Target(s_player);
  if (!view || !player || HomeScene::IsDisposed(view)) {
    rebuild_soon();
    return;
  }
  if (slow_tick && (object_property(view, "get_Parent") != root ||
                    object_property(root, "get_FirstChild") != view))
    put_first(root, view);

  if (s_sound_applied != g_settings.home_video_sound ||
      s_volume_applied != std::clamp(g_settings.home_video_volume, 0, 100))
    apply_sound(player, g_settings.home_video_sound);

  const int32_t status = player_status(player);
  if (status != s_last_status) {
    if (status >= 0 && status == s_status_playing)
      raise_effects();
    s_last_status = status;
  }
  if (status >= 0 && status == s_status_error) {
    fail("the player reported an error");
    return;
  }

  if (status >= 0 && status == s_status_playing)
    s_last_position = player_position(player);
  const bool shown = stage_wanted();
  s_hidden_checks = shown ? 0 : s_hidden_checks + 1;
  if (s_hidden_checks >= kReleaseAfterChecks) {
    release_player();
    return;
  }
  if (shown && s_played_checks >= 0 && s_status_playing >= 0 &&
      status != s_status_playing && ++s_start_checks >= 60) {
    char why[96];
    std::snprintf(why, sizeof(why),
                  "the player did not start playing in 30 s (status %d, "
                  "requests %d)",
                  status, server_requests());
    fail(why);
    return;
  }
  if (shown && status >= 0 &&
      (status == s_status_at_end || status == s_status_stopped)) {
    uint64_t start = 0;
    void *arguments[1] = {&start};
    call(player, "Play", 1, arguments);
  }

  if (shown && status >= 0 && status == s_status_paused) {
    if (++s_paused_checks % 8 == 2) {
      uint64_t position = s_last_position;
      void *arguments[1] = {&position};
      call(view, "Play", 1, arguments);
    }
  } else {
    s_paused_checks = 0;
  }

  if (status >= 0 && status == s_status_playing && s_played_checks >= 0 &&
      ++s_played_checks >= 4) {
    unlink(kPending);
    s_played_checks = -1;
    s_failures = 0;
  }
}

std::string lowercase(std::string text) {
  std::transform(text.begin(), text.end(), text.begin(), [](unsigned char ch) {
    return static_cast<char>(std::tolower(ch));
  });
  return text;
}

bool has_extension(const char *name,
                   std::initializer_list<const char *> extensions) {
  if (!name || name[0] == '.')
    return false;
  const std::string lower = lowercase(name);
  for (const char *extension : extensions) {
    const size_t length = std::strlen(extension);
    if (lower.size() > length &&
        lower.compare(lower.size() - length, length, extension) == 0)
      return true;
  }
  return false;
}

void scan() {
  (void)mkdir(ANIKETOS_DIST_USER_DATA_ROOT "/ShellUI", 0777);
  (void)mkdir(kVideoDirectory, 0777);
  std::vector<std::string> found;
  scan_directory(kVideoDirectory, found, kVideoExtensions);
  for (int slot = 0; slot < kUsbSlots; ++slot) {
    char directory[96];
    std::snprintf(directory, sizeof(directory), kUsbVideoDirectory, slot);
    scan_directory(directory, found, kVideoExtensions);
  }
  sort_by_file_name(found);
  s_videos = std::move(found);
  s_videos_scanned = true;
  s_scanned_frame = frame_count;
}

std::string wanted() {
  if (g_settings.home_video_random) {
    const bool on_now =
        AniketosTheme::CustomizationOn() && g_settings.home_video_enabled;
    if (!on_now || if_exists(kKillSwitch))
      return {};
    if (!s_videos_scanned ||
        (stage_wanted() && frame_count - s_scanned_frame >= 300))
      scan();
    if (!s_random_choice.empty() && if_exists(s_random_choice.c_str()) &&
        !random_failed(s_random_choice))
      return s_random_choice;
    s_random_choice = pick_random_video("");
    return s_random_choice;
  }
  static std::string answer;
  static bool on = false;
  static std::string chosen;
  const bool on_now =
      AniketosTheme::CustomizationOn() && g_settings.home_video_enabled;
  if (!slow_tick && on == on_now && chosen == g_settings.home_video_path)
    return answer;
  on = on_now;
  chosen = g_settings.home_video_path;
  answer.clear();
  if (!on || if_exists(kKillSwitch))
    return answer;
  if (!chosen.empty() && if_exists(chosen.c_str()))
    return answer = chosen;
  if (!s_videos_scanned ||
      (stage_wanted() && frame_count - s_scanned_frame >= 300))
    scan();
  for (const std::string &path : s_videos)
    if (if_exists(path.c_str()))
      return answer = path;
  return answer;
}

bool video_on_screen(const std::string &file, bool held) {
  if (file.empty() || held)
    return false;
  switch (s_state) {
  case State::Failed:
  case State::Off:
    return false;
  case State::Waiting:
    return s_failures == 0;
  default:
    return true;
  }
}

void tick_playback() {
  if (!s_videos_scanned)
    scan();
  if (!g_settings.home_background_fade)
    reset_fade();
  const uint64_t now = AniketosUI::MonotonicMs();

  if (s_switch_pending) {
    const bool cancel = !g_settings.home_video_random ||
                        !g_settings.home_video_enabled ||
                        if_exists(kKillSwitch);
    if (cancel) {
      s_switch_pending = false;
      s_hold_black = false;
      reset_fade();
    } else if (!g_settings.home_background_fade || fade_black()) {
      s_switch_pending = false;
      const std::string next = pick_random_video(s_current);
      if (next.empty()) {
        s_state = State::Failed;
        s_hold_black = false;
        fade_to_black(false);
        X5Guard::Diag::FeatureOff(
            "HomeVideo", "no video left for random playback");
        return;
      }
      s_random_choice = next;
      reset_playback();
      s_visible_ms = 0;
      s_visible_at_ms = 0;
      s_retry_at = frame_count;
      s_hold_black = g_settings.home_background_fade;
    }
  }

  const std::string file = wanted();
  const bool held = decoder_held();
  tick_image(video_on_screen(file, held));
  if (file != s_current && s_state != State::Idle)
    reset_playback();
  if (file.empty()) {
    if (s_switch_pending) {
      s_switch_pending = false;
      s_hold_black = false;
      fade_to_black(false);
    }
    return;
  }

  switch (s_state) {
  case State::Idle:
    if (frame_count < s_retry_at)
      return;
    if (pending_starts() >= 2) {
      X5Guard::Diag::FeatureOff("HomeVideo",
                                "the last start never finished (ShellUI "
                                "restarted during it)");
      s_current = file;
      s_state = State::Off;
      s_hold_black = false;
      fade_to_black(false);
      return;
    }
    if (!start_server()) {
      X5Guard::Diag::FeatureOff("HomeVideo",
                                "loopback video server did not start");
      s_current = file;
      s_state = State::Off;
      s_hold_black = false;
      fade_to_black(false);
      return;
    }
    s_current = file;
    set_served(file);
    {
      int width = 0;
      int height = 0;
      const bool sized = mp4_video_size(file.c_str(), &width, &height);
      s_current_uhd = sized && (width > 1920 || height > 1080);
    }
    s_state = State::Waiting;
    s_retry_at = frame_count;
    break;
  case State::Waiting: {
    MonoObject *root = stage();
    if (!root || frame_count < s_retry_at || !stage_wanted() || held)
      return;
    mark_pending();
    X5Guard::Diag::Scope scope("HomeVideo");
    if (build(root)) {
      s_state = State::Playing;
      s_played_checks = 0;
      s_start_checks = 0;
      s_paused_checks = 0;
      s_visible_ms = 0;
      s_visible_at_ms = now;
      if (s_hold_black) {
        s_hold_black = false;
        fade_to_black(false);
      }
    } else {
      fail("the player could not be built");
    }
    break;
  }
  case State::Hidden:
    if (stage_wanted() && stage()) {
      s_state = State::Waiting;
      s_retry_at = frame_count;
    }
    break;
  case State::Playing:
    if (held) {
      release_player();
    } else if (MonoObject *root = stage()) {
      watch(root);
      if (s_state != State::Playing)
        break;
      if (stage_wanted()) {
        if (!s_visible_at_ms)
          s_visible_at_ms = now;
        if (now > s_visible_at_ms)
          s_visible_ms += now - s_visible_at_ms;
        s_visible_at_ms = now;
        const int interval_seconds =
            std::clamp(g_settings.home_video_interval, 5, 600);
        if (g_settings.home_video_random && !s_switch_pending &&
            s_visible_ms >=
                static_cast<uint64_t>(interval_seconds) * 1000ull) {
          s_switch_pending = true;
          if (g_settings.home_background_fade)
            fade_to_black(true);
        }
      } else {
        s_visible_at_ms = now;
      }
    } else {
      rebuild_soon();
    }
    break;
  default:
    break;
  }
}

}

void scan_directory(const char *directory, std::vector<std::string> &found,
                    std::initializer_list<const char *> extensions) {
  DIR *handle = opendir(directory);
  if (!handle)
    return;
  while (dirent *entry = readdir(handle)) {
    if (!has_extension(entry->d_name, extensions))
      continue;
    const std::string path = std::string(directory) + "/" + entry->d_name;
    struct stat info {};
    if (stat(path.c_str(), &info) == 0 && S_ISREG(info.st_mode) &&
        info.st_size > 0)
      found.push_back(path);
  }
  closedir(handle);
}

void sort_by_file_name(std::vector<std::string> &files) {
  std::sort(files.begin(), files.end(),
            [](const std::string &left, const std::string &right) {
              return lowercase(AniketosUI::FileName(left)) <
                     lowercase(AniketosUI::FileName(right));
            });
}

const std::vector<std::string> &Videos(bool rescan) {
  if (rescan || !s_videos_scanned)
    scan();
  return s_videos;
}

std::string Shown(bool *video) {
  const std::string file = wanted();
  *video = video_on_screen(file, false);
  return *video ? file : shown_picture(false);
}

void Restart() {
  reset_playback();
  s_played_checks = 0;
  s_start_checks = 0;
  s_random_choice.clear();
  s_random_bag.clear();
  s_random_cursor = 0;
  s_random_signature = 0;
  s_failed_random.clear();
  s_visible_ms = 0;
  s_visible_at_ms = 0;
  s_switch_pending = false;
  s_hold_black = false;
  reset_fade();
  unlink(kPending);
}

void Tick() {
  ++frame_count;
  tick_stage();
  tick_fade();
  if (frame_count % 30 != 0)
    return;
  slow_tick = frame_count % 300 == 0;
  tick_playback();
  MonoObject *base =
      s_state == State::Playing ? Reflect::Target(s_view) : nullptr;
  tick_effects(base ? base : picture_widget());
}

}
