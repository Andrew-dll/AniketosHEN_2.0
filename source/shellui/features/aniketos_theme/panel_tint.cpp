/* Copyright (C) 2026 AniketosHEN — shared native PS5 UI background theming. */

#include "aniketos_shell/system_ui/devkit_overlay.hpp"
#include "aniketos_ui/mono_symbols.hpp"
#include "aniketos_ui/monotonic_clock.hpp"
#include "aniketos_ui/pui_primitives.hpp"
#include "aniketos_ui/ui_color.hpp"
#include "aniketos_theme/customization.hpp"
#include "aniketos_theme/panel_tint.hpp"

#include "aniketos_theme/icon_color.hpp"
#include "aniketos_theme/mono_text.hpp"

#include "external_symbols.hpp"
#include "hooked_funcs.hpp"
#include "x5guard/diag.hpp"
#include "aniketos_theme/animation.hpp"
#include "aniketos_theme/color.hpp"
#include "aniketos_theme/global_theme.hpp"
#include "aniketos_theme/theme_config.hpp"

#include <aniketos/detour.h>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <string>
#include <vector>

#include "aniketos_theme/toggle_styles.hpp"

namespace AniketosTheme::PanelTint {
namespace {

using AniketosUI::MonotonicMs;
using AniketosUI::UIColor;

constexpr uint64_t kFrameIntervalMs = 50;
constexpr size_t kMaxTrackedPanels = 2048;
constexpr size_t kMaxTokenCacheEntries = 256;
constexpr RGB kFocusBlackFloor{0.006f, 0.004f, 0.006f};
constexpr float kFocusThemeGain = 0.10f;
constexpr float kFocusWashBase = 0.75f;
constexpr float kFocusWashMax = 0.92f;
constexpr float kLightSurfaceBrightness = 0.7f;
constexpr float kLightSurfaceAlpha = 0.5f;

template <typename Value> struct Tracked {
  uint32_t handle = 0;
  Value original{};
};

using ColorSetter = void (*)(MonoObject *, UIColor);
using OpacitySetter = void (*)(MonoObject *, float);
using ObjectGetter = MonoObject *(*)(MonoObject *);
using StringGetter = MonoString *(*)(MonoObject *);
using TryTokenColor = bool (*)(MonoObject *, MonoString *, UIColor *, int32_t);

ColorSetter s_set_background_original = nullptr;
OpacitySetter s_set_basemat_opacity_original = nullptr;
ObjectGetter s_get_widget_parent = nullptr;
StringGetter s_get_test_id = nullptr;
TryTokenColor s_try_token_color_original = nullptr;
std::vector<Tracked<UIColor>> s_panels;
std::vector<Tracked<float>> s_basemat_opacities;
uint64_t s_animation_started_ms = 0;
uint64_t s_last_frame_ms = 0;
uint64_t s_last_config = 0;
uint32_t s_last_theme_bytes = 0;
bool s_installed = false;
bool s_last_enabled = false;

bool panels_on() {
  return CustomizationOn() && g_settings.shell_ui_panels_enabled;
}

std::string ascii_lower(std::string value) {
  for (char &c : value) {
    if (c >= 'A' && c <= 'Z')
      c = static_cast<char>(c - 'A' + 'a');
  }
  return value;
}

bool contains_any(const std::string &value,
                  std::initializer_list<const char *> needles) {
  return std::any_of(needles.begin(), needles.end(),
                     [&value](const char *needle) {
                       return value.find(needle) != std::string::npos;
                     });
}

bool surface_token(const std::string &key) {
  const std::string lower = ascii_lower(key);
  if (!contains_any(lower, {"background", "basemat", "surface", "panel",
                            "dialog", "modal", "popup", "menu", "card",
                            "container"}))
    return false;
  return !contains_any(lower, {"text", "icon", "focus", "border",
                               "separator", "shadow", "button",
                               "disabled", "progress", "slider"});
}

struct TokenFacts {
  uint64_t hash;
  bool surface;
  bool icon;
};

TokenFacts token_facts(MonoString *managed_key) {
  static TokenFacts table[kMaxTokenCacheEntries] = {};
  const uint64_t hash = MonoText::Hash(managed_key);
  if (!hash)
    return {0, false, false};
  const size_t start = static_cast<size_t>(hash % kMaxTokenCacheEntries);
  for (size_t probe = 0; probe < kMaxTokenCacheEntries; ++probe) {
    TokenFacts &slot = table[(start + probe) % kMaxTokenCacheEntries];
    if (slot.hash == hash)
      return slot;
    if (!slot.hash) {
      const std::string key = Mono_to_String(managed_key);
      slot = {hash, surface_token(key), IconColor::TokenIsIcon(key)};
      return slot;
    }
  }
  const std::string key = Mono_to_String(managed_key);
  return {hash, surface_token(key), IconColor::TokenIsIcon(key)};
}

const char *object_class_name(MonoObject *object) {
  MonoClass *klass =
      object && mono_object_get_class ? mono_object_get_class(object) : nullptr;
  return klass && mono_class_get_name ? mono_class_get_name(klass) : nullptr;
}

bool excluded_panel(MonoObject *object) {
  if (!mono_object_get_class || !mono_class_get_name)
    return true;
  if (!object || AniketosUI::Pui::IsOwn(object) ||
      DevkitOverlay::Owns(object))
    return true;
  const char *name = object_class_name(object);
  if (!name)
    return false;

  if (std::strstr(name, "BGLayer") ||
      std::strcmp(name, "FullScreenBasemat") == 0 ||
      std::strcmp(name, "ImageBasemat") == 0 ||
      std::strcmp(name, "PanelBasemat") == 0 ||
      std::strcmp(name, "ReactPanel") == 0 ||
      std::strstr(name, "BaseMatLayer"))
    return true;
  if (!std::strstr(name, "FocusLayer") || !s_get_test_id)
    return false;
  const MonoString *test_id = s_get_test_id(object);
  return MonoText::ContainsAscii(test_id, "toast") ||
         MonoText::ContainsAscii(test_id, "notification") ||
         MonoText::ContainsAscii(test_id, "banner") ||
         MonoText::EqualsAscii(test_id, "tile-item-focus-layer") ||
         MonoText::ContainsAscii(test_id, "overlay-screen");
}

template <typename Value> MonoObject *target_of(const Tracked<Value> &entry) {
  return entry.handle && mono_gchandle_get_target
             ? mono_gchandle_get_target(entry.handle)
             : nullptr;
}

template <typename Value> void remove_dead(std::vector<Tracked<Value>> &list) {
  if (!mono_gchandle_get_target)
    return;
  list.erase(std::remove_if(list.begin(), list.end(),
                            [](const Tracked<Value> &entry) {
                              if (target_of(entry))
                                return false;
                              if (entry.handle && mono_gchandle_free)
                                mono_gchandle_free(entry.handle);
                              return true;
                            }),
             list.end());
}

template <typename Value>
bool track(std::vector<Tracked<Value>> &list, MonoObject *object,
           Value original) {
  const auto found = std::find_if(list.begin(), list.end(),
                                  [object](const Tracked<Value> &entry) {
                                    return target_of(entry) == object;
                                  });
  if (found != list.end()) {
    found->original = original;
    return true;
  }
  remove_dead(list);
  if (list.size() >= kMaxTrackedPanels || !mono_gchandle_new_weakref ||
      !mono_gchandle_get_target)
    return false;
  const uint32_t handle = mono_gchandle_new_weakref(object, 0);
  if (!handle)
    return false;
  list.push_back({handle, original});
  return true;
}

RGB animated_theme_color(uint64_t now) {
  if (GlobalTheme::OwnsLook())
    return GlobalTheme::Color(now);
  if (!s_animation_started_ms)
    s_animation_started_ms = now;
  ThemeConfig config{};
  config.base = {g_settings.shell_ui_panels_r / 255.0f,
                 g_settings.shell_ui_panels_g / 255.0f,
                 g_settings.shell_ui_panels_b / 255.0f};
  config.glow = config.base;
  config.animation = static_cast<AnimationMode>(std::clamp(
      g_settings.shell_ui_panels_animation, 0, AnimationModeCount() - 1));
  config.animation_speed = g_settings.shell_ui_panels_animation_speed / 100.0f;
  const float elapsed =
      static_cast<float>(now - s_animation_started_ms) / 1000.0f;
  return EvaluateAnimation(config, elapsed).base;
}

float opacity_scale() {
  return std::clamp(g_settings.shell_ui_panels_opacity / 100.0f, 0.0f,
                    2.0f);
}

UIColor tint(UIColor original, RGB theme) {
  const RGB source{std::clamp(original.r, 0.0f, 1.0f),
                   std::clamp(original.g, 0.0f, 1.0f),
                   std::clamp(original.b, 0.0f, 1.0f)};
  // The system draws dark text and icons on solid white surfaces, so they stay
  // white. Faint white overlays on dark panels still take the theme.
  if (original.a >= kLightSurfaceAlpha &&
      LightNeutral(source, kLightSurfaceBrightness))
    return original;
  const float amount =
      std::clamp(g_settings.shell_ui_panels_strength / 100.0f, 0.0f, 1.0f);
  const RGB result = TintPreservingBrightness(source, theme, amount);
  return {result.r, result.g, result.b,
          std::clamp(original.a * opacity_scale(), 0.0f, 1.0f),
          original.color_space};
}

uint64_t config_signature() {
  uint64_t value = 0;
  const auto add = [&value](uint64_t radix, int setting, int low, int high) {
    value = value * radix +
            static_cast<uint64_t>(std::clamp(setting, low, high));
  };
  add(1, g_settings.shell_ui_panels_animation, 0, AnimationModeCount() - 1);
  add(401, g_settings.shell_ui_panels_animation_speed, 25, 400);
  add(256, g_settings.shell_ui_panels_r, 0, 255);
  add(256, g_settings.shell_ui_panels_g, 0, 255);
  add(256, g_settings.shell_ui_panels_b, 0, 255);
  add(101, g_settings.shell_ui_panels_strength, 0, 100);
  add(201, g_settings.shell_ui_panels_opacity, 0, 200);
  add(2, GlobalTheme::OwnsLook() ? 1 : 0, 0, 1);
  add(2, GlobalTheme::LookAnimated() ? 1 : 0, 0, 1);
  add(256, static_cast<int>(g_settings.vsh_left_r * 255.0f), 0, 255);
  add(256, static_cast<int>(g_settings.vsh_left_g * 255.0f), 0, 255);
  add(256, static_cast<int>(g_settings.vsh_left_b * 255.0f), 0, 255);
  return value;
}

void set_background_hook(MonoObject *object, UIColor color) {
  if (!s_set_background_original)
    return;
  if (ToggleStyles::OnPanelBackground(object, color) || !object ||
      color.a <= 0.01f || excluded_panel(object) ||
      !track(s_panels, object, color) || !panels_on()) {
    s_set_background_original(object, color);
    return;
  }
  s_set_background_original(
      object, tint(color, animated_theme_color(MonotonicMs())));
}

void set_basemat_opacity_hook(MonoObject *object, float opacity) {
  if (!s_set_basemat_opacity_original)
    return;
  if (object)
    (void)track(s_basemat_opacities, object, opacity);
  s_set_basemat_opacity_original(object, opacity);
}

bool try_token_color_hook(MonoObject *manager, MonoString *managed_key,
                          UIColor *color, int32_t theme_override) {
  if (!s_try_token_color_original)
    return false;
  const bool found = s_try_token_color_original(manager, managed_key, color,
                                                 theme_override);
  if (!found || !color || !CustomizationOn())
    return found;
  const TokenFacts facts = token_facts(managed_key);
  if (facts.icon)
    (void)IconColor::TintIconToken(&color->r, &color->g, &color->b);
  if (facts.surface && panels_on())
    *color = tint(*color, animated_theme_color(MonotonicMs()));
  return found;
}

void reapply_basemat_opacities() {
  if (!s_set_basemat_opacity_original)
    return;
  for (const Tracked<float> &basemat : s_basemat_opacities) {
    if (MonoObject *object = target_of(basemat))
      s_set_basemat_opacity_original(object, basemat.original);
  }
}

void restore_all() {
  for (const Tracked<UIColor> &panel : s_panels) {
    if (MonoObject *object = target_of(panel))
      s_set_background_original(object, panel.original);
  }
  reapply_basemat_opacities();
}

}

void Install(MonoImage *pui) {
  if (s_installed || !pui)
    return;
  X5Guard::Diag::Scope scope("PanelTint");
  MonoClass *panel =
      mono_class_from_name(pui, "Sce.PlayStation.PUI.UI3", "Panel");
  MonoClass *panel_basemat =
      mono_class_from_name(pui, "Sce.PlayStation.PUI.UI3", "PanelBasemat");
  MonoClass *style_manager =
      mono_class_from_name(pui, "Sce.PlayStation.PUI.UI3", "StyleManager");
  MonoClass *widget =
      mono_class_from_name(pui, "Sce.PlayStation.PUI.UI3", "Widget");
  s_get_test_id = reinterpret_cast<StringGetter>(
      Get_Address_of_Method(pui, widget, "get_TestId", 0));
  s_get_widget_parent = reinterpret_cast<ObjectGetter>(
      Get_Address_of_Method(pui, widget, "get_Parent", 0));
  const uint64_t setter =
      Get_Address_of_Method(pui, panel, "set_BackgroundColor", 1);
  s_installed =
      setter &&
      InstallDetour(setter, reinterpret_cast<void *>(&set_background_hook),
                    reinterpret_cast<void **>(&s_set_background_original));
  const uint64_t basemat_opacity_setter = Get_Address_of_Method(
      pui, panel_basemat, "set_BasematOpacity", 1);
  if (basemat_opacity_setter)
    (void)InstallDetour(
        basemat_opacity_setter,
        reinterpret_cast<void *>(&set_basemat_opacity_hook),
        reinterpret_cast<void **>(&s_set_basemat_opacity_original));
  const uint64_t try_token_color =
      style_manager ? Get_Address_of_Method(pui, style_manager,
                                            "TryGetComponentTokenColor", 3)
                    : 0;
  if (!style_manager)
    X5Guard::Diag::FeatureOff(
        "PanelTint", "style token tint off: UI3.StyleManager not in PUI");
  if (try_token_color)
    (void)InstallDetour(
        try_token_color,
        reinterpret_cast<void *>(&try_token_color_hook),
        reinterpret_cast<void **>(&s_try_token_color_original));
  if (!s_installed)
    X5Guard::Diag::FeatureOff(
        "PanelTint", std::string("UI3.Panel.set_BackgroundColor ") +
                         (!panel    ? "class Panel not found"
                          : !setter ? "method not found"
                                    : "detour not installed"));
}

void ApplyFocusHierarchy(MonoObject *focus_layer,
                         const std::string &test_id) {
  if (!focus_layer || !panels_on() ||
      test_id.rfind("fc-list-item-", 0) != 0 || !s_get_widget_parent ||
      !s_set_background_original)
    return;

  MonoObject *node = s_get_widget_parent(focus_layer);
  for (unsigned depth = 1; node && depth < 18; ++depth) {
    const char *name = object_class_name(node);
    if (name && std::strcmp(name, "ReactFocusLayer") == 0) {
      const RGB theme = animated_theme_color(MonotonicMs());
      const float strength = std::clamp(
          g_settings.shell_ui_panels_strength / 100.0f, 0.0f, 1.0f);
      const RGB wash{
          std::clamp(kFocusBlackFloor.r + theme.r * kFocusThemeGain, 0.0f,
                     1.0f),
          std::clamp(kFocusBlackFloor.g + theme.g * kFocusThemeGain, 0.0f,
                     1.0f),
          std::clamp(kFocusBlackFloor.b + theme.b * kFocusThemeGain, 0.0f,
                     1.0f)};
      const float wash_alpha = std::clamp(
          kFocusWashBase * opacity_scale() * strength, 0.0f, kFocusWashMax);
      s_set_background_original(
          node, {wash.r, wash.g, wash.b, wash_alpha, 0});
      return;
    }
    MonoObject *parent = s_get_widget_parent(node);
    if (!parent || parent == node)
      break;
    node = parent;
  }
}

void Tick() {
  if (!s_installed || !s_set_background_original)
    return;

  if (!panels_on()) {
    if (s_last_enabled)
      restore_all();
    s_last_enabled = false;
    return;
  }

  const uint64_t now = MonotonicMs();
  const uint64_t signature = config_signature();
  const bool config_changed = !s_last_enabled || signature != s_last_config;
  const bool animated = g_settings.shell_ui_panels_animation != 0 ||
                        GlobalTheme::LookAnimated();
  if (animated && s_last_frame_ms && now - s_last_frame_ms < kFrameIntervalMs)
    return;
  if (!animated && !config_changed)
    return;
  s_last_frame_ms = now;
  const RGB theme = animated_theme_color(now);
  const uint32_t theme_bytes = RGBBytes(theme);
  if (!config_changed && theme_bytes == s_last_theme_bytes)
    return;
  s_last_theme_bytes = theme_bytes;
  remove_dead(s_panels);
  remove_dead(s_basemat_opacities);
  for (const Tracked<UIColor> &panel : s_panels) {
    if (MonoObject *object = target_of(panel))
      s_set_background_original(object, tint(panel.original, theme));
  }
  reapply_basemat_opacities();
  s_last_config = signature;
  s_last_enabled = true;
}

}
