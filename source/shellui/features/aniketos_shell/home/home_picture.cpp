#include "aniketos_shell/home/home_video.hpp"
#include "home_video_internal.hpp"

#include "aniketos_theme/customization.hpp"
#include "aniketos_ui/monotonic_clock.hpp"
#include "x5guard/diag.hpp"

#include <aniketos/fs.h>
#include <algorithm>
#include <sys/stat.h>

namespace HomeVideo {
namespace {

constexpr const char *kImageDirectory =
    ANIKETOS_DIST_USER_DATA_ROOT "/ShellUI/background";
constexpr std::initializer_list<const char *> kImageExtensions = {
    ".png", ".jpg", ".jpeg"};
constexpr const char *kImageWidgetName = "id_aniketos_home_image";

uint32_t s_image_widget = 0;
std::vector<std::string> s_images;
bool s_images_scanned = false;
int s_images_scanned_frame = 0;
std::string s_image_current;
std::string s_random_choice;
std::vector<std::string> s_random_bag;
size_t s_random_cursor = 0;
uint64_t s_random_signature = 0;
std::vector<std::string> s_failed_random;
uint64_t s_visible_ms = 0;
uint64_t s_visible_at_ms = 0;
bool s_switch_pending = false;
bool s_hold_black = false;

void scan_images() {
  (void)mkdir(ANIKETOS_DIST_USER_DATA_ROOT "/ShellUI", 0777);
  (void)mkdir(kImageDirectory, 0777);
  std::vector<std::string> found;
  scan_directory(kImageDirectory, found, kImageExtensions);
  sort_by_file_name(found);
  s_images = std::move(found);
  s_images_scanned = true;
  s_images_scanned_frame = frame_count;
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

std::string pick_random_image(const std::string &avoid) {
  std::vector<std::string> files;
  files.reserve(s_images.size());
  for (const std::string &path : s_images)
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

std::string wanted_image(bool video_shown) {
  if (g_settings.home_image_random) {
    const bool enabled_now = AniketosTheme::CustomizationOn() &&
                             g_settings.home_image_enabled && !video_shown;
    if (!enabled_now || if_exists(kKillSwitch))
      return {};
    if (!s_images_scanned ||
        (stage_wanted() && frame_count - s_images_scanned_frame >= 300))
      scan_images();
    if (!s_random_choice.empty() && if_exists(s_random_choice.c_str()) &&
        !random_failed(s_random_choice))
      return s_random_choice;
    s_random_choice = pick_random_image("");
    return s_random_choice;
  }
  static std::string answer;
  static bool enabled = false;
  static std::string chosen;
  const bool enabled_now = AniketosTheme::CustomizationOn() &&
                           g_settings.home_image_enabled && !video_shown;
  if (!slow_tick && enabled == enabled_now &&
      chosen == g_settings.home_image_path)
    return answer;
  enabled = enabled_now;
  chosen = g_settings.home_image_path;
  answer.clear();
  if (!enabled || if_exists(kKillSwitch))
    return answer;
  if (!chosen.empty() && if_exists(chosen.c_str()))
    return answer = chosen;
  if (!s_images_scanned ||
      (stage_wanted() && frame_count - s_images_scanned_frame >= 300))
    scan_images();
  for (const std::string &path : s_images)
    if (if_exists(path.c_str()))
      return answer = path;
  return answer;
}

void drop_image() {
  remove_widget(Reflect::Target(s_image_widget));
  Reflect::Release(s_image_widget);
  s_image_current.clear();
}

bool build_image(MonoObject *root, const std::string &path) {
  MonoObject *box = make(ui3_class("ImageBox"));
  if (!box) {
    X5Guard::Diag::FeatureOff("HomePicture",
                              "UI3.ImageBox could not be made (no class or "
                              ".ctor/0)");
    return false;
  }
  s_image_widget = mono_gchandle_new(box, true);
  const ScreenSize size = size_of(root);
  if (!prepare_layer(box, size, kImageWidgetName, "AspectOutside") ||
      !load_image(box, path.c_str()) || !put_first(root, box))
    return false;
  return true;
}

bool advance_random_image() {
  const std::string current =
      s_image_current.empty() ? s_random_choice : s_image_current;
  const std::string next = pick_random_image(current);
  if (next.empty())
    return false;
  s_random_choice = next;
  drop_image();
  s_visible_ms = 0;
  s_visible_at_ms = 0;
  return true;
}

}

bool load_image(MonoObject *box, const char *path) {
  void *arguments[1] = {mono_string_new(mono_domain_get(), path)};
  return call(box, "LoadAsync", 1, arguments);
}

void tick_image(bool video_shown) {
  if (!s_images_scanned)
    scan_images();
  if (!g_settings.home_background_fade)
    reset_fade();
  const bool enabled_now = AniketosTheme::CustomizationOn() &&
                           g_settings.home_image_enabled && !video_shown &&
                           !if_exists(kKillSwitch);
  const bool random_on = enabled_now && g_settings.home_image_random;
  const uint64_t now = AniketosUI::MonotonicMs();

  if (!random_on && (s_switch_pending || s_hold_black)) {
    s_switch_pending = false;
    s_hold_black = false;
    reset_fade();
  }

  if (s_switch_pending) {
    if (!g_settings.home_background_fade || fade_black()) {
      s_switch_pending = false;
      if (advance_random_image()) {
        s_hold_black = g_settings.home_background_fade;
      } else {
        s_hold_black = false;
        fade_to_black(false);
      }
    }
  }

  const std::string file = wanted_image(video_shown);
  MonoObject *widget = Reflect::Target(s_image_widget);
  const bool gone = widget && HomeScene::IsDisposed(widget);
  if (file != s_image_current || gone) {
    drop_image();
    if (file.empty()) {
      if (s_hold_black) {
        s_hold_black = false;
        fade_to_black(false);
      }
      return;
    }
    MonoObject *root = stage();
    if (!root)
      return;
    X5Guard::Diag::Scope scope("HomePicture");
    if (!build_image(root, file)) {
      drop_image();
      if (random_on) {
        if (!random_failed(file))
          s_failed_random.push_back(file);
        if (s_random_choice == file)
          s_random_choice.clear();
        s_random_signature = 0;
      }
      s_hold_black = false;
      fade_to_black(false);
      return;
    }
    s_image_current = file;
    s_visible_ms = 0;
    s_visible_at_ms = now;
    if (s_hold_black) {
      s_hold_black = false;
      fade_to_black(false);
    }
    return;
  }

  if (random_on && !s_image_current.empty()) {
    if (stage_wanted()) {
      if (!s_visible_at_ms)
        s_visible_at_ms = now;
      if (now > s_visible_at_ms)
        s_visible_ms += now - s_visible_at_ms;
      s_visible_at_ms = now;
      const int interval_seconds =
          std::clamp(g_settings.home_image_interval, 5, 600);
      if (!s_switch_pending &&
          s_visible_ms >= static_cast<uint64_t>(interval_seconds) * 1000ull) {
        if (g_settings.home_background_fade) {
          s_switch_pending = true;
          fade_to_black(true);
        } else {
          advance_random_image();
          return;
        }
      }
    } else {
      s_visible_at_ms = now;
    }
  } else {
    s_visible_at_ms = 0;
  }

  if (!widget || !slow_tick)
    return;
  MonoObject *root = stage();
  if (root && (object_property(widget, "get_Parent") != root ||
               object_property(root, "get_FirstChild") != widget))
    put_first(root, widget);
}

MonoObject *picture_widget() { return Reflect::Target(s_image_widget); }

std::string shown_picture(bool video_shown) { return wanted_image(video_shown); }

const std::vector<std::string> &Images(bool rescan) {
  if (rescan || !s_images_scanned)
    scan_images();
  return s_images;
}

void RestartImage() {
  drop_image();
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
}

}
