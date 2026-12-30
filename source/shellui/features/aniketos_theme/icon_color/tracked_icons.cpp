#include "icon_color_internal.hpp"

#include "aniketos_theme/color.hpp"
#include "aniketos_theme/customization.hpp"
#include "aniketos_theme/global_theme.hpp"
#include "aniketos_theme/icon_color.hpp"
#include "aniketos_ui/mono_reflect.hpp"
#include "aniketos_ui/monotonic_clock.hpp"
#include "x5guard/diag.hpp"
#include <algorithm>
#include <cstddef>

namespace AniketosTheme::IconColor {
namespace {

namespace Reflect = AniketosUI::Reflect;

constexpr size_t kMaxTracked = 4096;
constexpr size_t kMinPruneAt = 256;
constexpr uint64_t kFrameIntervalMs = 50;
constexpr UIColor kWhite{1.0f, 1.0f, 1.0f, 1.0f, 0};

struct TrackedIcon {
  uint32_t handle = 0;
  MonoObject *object = nullptr;
  MonoMethod *setter = nullptr;
  UIColor restore{};
};

std::vector<TrackedIcon> s_tracked;
uint32_t s_last_rainbow = 0;
bool s_has_last_rainbow = false;
uint64_t s_last_frame_ms = 0;
size_t s_prune_at = kMinPruneAt;
MonoObject *s_being_set = nullptr;
bool s_tint_shown = false;

void refresh_prune_target() {
  s_prune_at =
      std::min(kMaxTracked, std::max(kMinPruneAt, s_tracked.size() * 2));
}

TrackedIcon *find_tracked(MonoObject *object) {
  for (TrackedIcon &entry : s_tracked) {
    if (entry.object == object && Reflect::Target(entry.handle) == object)
      return &entry;
  }
  return nullptr;
}

void erase_tracked(const std::vector<size_t> &indices) {
  for (size_t i = indices.size(); i > 0; --i) {
    const size_t index = indices[i - 1];
    Reflect::Release(s_tracked[index].handle);
    s_tracked.erase(s_tracked.begin() + static_cast<std::ptrdiff_t>(index));
  }
  refresh_prune_target();
}

void prune_tracked() {
  std::vector<size_t> dead;
  for (size_t i = 0; i < s_tracked.size(); ++i) {
    MonoObject *object = Reflect::Target(s_tracked[i].handle);
    if (!object || object_disposed(object))
      dead.push_back(i);
  }
  erase_tracked(dead);
}

bool apply_entry(const TrackedIcon &entry, MonoObject *object,
                 const UIColor &color) {
  UIColor applied = color;
  applied.a = entry.restore.a;
  applied.color_space = entry.restore.color_space;
  return set_color(entry.setter, object, applied);
}

void apply_to_visible(const UIColor &color) {
  std::vector<size_t> drop;
  for (size_t i = 0; i < s_tracked.size(); ++i) {
    MonoObject *object = Reflect::Target(s_tracked[i].handle);
    if (!object || object_disposed(object)) {
      drop.push_back(i);
      continue;
    }
    if (!apply_entry(s_tracked[i], object, color))
      drop.push_back(i);
  }
  erase_tracked(drop);
}

void apply_all(const UIColor &color) {
  prune_tracked();
  apply_to_visible(color);
}

void restore_tracked() {
  prune_tracked();
  for (size_t i = 0; i < s_tracked.size(); ++i) {
    MonoObject *object = Reflect::Target(s_tracked[i].handle);
    if (object && !object_disposed(object))
      (void)set_color(s_tracked[i].setter, object, s_tracked[i].restore);
  }
  for (TrackedIcon &entry : s_tracked)
    Reflect::Release(entry.handle);
  s_tracked.clear();
  s_prune_at = kMinPruneAt;
}

}

void track_object(MonoObject *object, MonoMethod *setter,
                  const UIColor &restore) {
  if (!object || !setter || find_tracked(object))
    return;
  if (s_tracked.size() >= kMaxTracked) {
    prune_tracked();
    if (s_tracked.size() >= kMaxTracked)
      return;
  }
  TrackedIcon entry{};
  entry.object = object;
  entry.setter = setter;
  entry.restore = restore;
  Reflect::Hold(entry.handle, object);
  if (entry.handle)
    s_tracked.push_back(entry);
}

void note_system_color(MonoObject *object, MonoMethod *setter,
                       const UIColor &color) {
  if (object == s_being_set)
    return;
  if (TrackedIcon *entry = find_tracked(object))
    entry->restore = color;
  else
    track_object(object, setter, color);
}

bool set_color(MonoMethod *setter, MonoObject *object, UIColor color) {
  void *args[1] = {&color};
  MonoObject *exception = nullptr;
  MonoObject *const outer = s_being_set;
  s_being_set = object;
  mono_runtime_invoke(setter, object, args, &exception);
  s_being_set = outer;
  return !exception;
}

void leave_untinted(MonoObject *object) {
  TrackedIcon *found = find_tracked(object);
  if (!found)
    return;
  const TrackedIcon entry = *found;
  s_tracked.erase(s_tracked.begin() + (found - s_tracked.data()));
  refresh_prune_target();
  if (!object_disposed(object))
    set_color(entry.setter, object, entry.restore);
  uint32_t handle = entry.handle;
  Reflect::Release(handle);
}

bool being_set(MonoObject *object) { return object == s_being_set; }

bool tracked(MonoObject *object) { return find_tracked(object) != nullptr; }

bool tint_image(MonoObject *object) {
  UIColor original = kWhite;
  const bool known = read_color(s_image_filter.getter, object, &original);
  if (known && !tracked(object) && !system_white(original))
    return true;
  if (!set_color(s_image_filter.setter, object, current_color()))
    return false;
  if (known)
    track_object(object, s_image_filter.setter, original);
  return true;
}

void Tick() {
  X5Guard::Diag::Scope scope("IconColor");
  if (s_tracked.size() >= s_prune_at && s_tracked.size() < kMaxTracked)
    prune_tracked();
  if (!feature_on()) {
    s_has_last_rainbow = false;
    if (s_tint_shown) {
      s_tint_shown = false;
      restore_tracked();
    }
    return;
  }
  s_tint_shown = true;
  const bool animated = g_settings.system_icon_color_animation == 1 ||
                        AniketosTheme::GlobalTheme::Animated();
  const uint64_t now = AniketosUI::MonotonicMs();
  if (now - s_last_frame_ms < kFrameIntervalMs)
    return;
  const UIColor color = current_color();
  const uint32_t bytes = RGBBytes({color.r, color.g, color.b});
  if (s_has_last_rainbow && bytes == s_last_rainbow)
    return;
  s_last_frame_ms = now;
  s_last_rainbow = bytes;
  s_has_last_rainbow = true;
  apply_to_visible(color);
  if (!animated)
    run_scene_scan();
}

void RequestApply() {
  X5Guard::Diag::Scope scope("IconColor");
  restart_rainbow();
  s_has_last_rainbow = false;
  if (!feature_on())
    return;
  const UIColor color = current_color();
  s_last_rainbow = RGBBytes({color.r, color.g, color.b});
  s_has_last_rainbow = true;
  apply_all(color);
  run_scene_scan();
}

}
