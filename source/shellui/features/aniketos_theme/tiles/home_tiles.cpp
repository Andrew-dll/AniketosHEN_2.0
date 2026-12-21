#include "aniketos_theme/tiles/home_tiles.hpp"
#include "home_tiles_internal.hpp"

#include "aniketos_theme/animation.hpp"
#include "aniketos_theme/color.hpp"
#include "aniketos_theme/customization.hpp"
#include "aniketos_theme/global_theme.hpp"
#include "aniketos_theme/panel_tint.hpp"
#include "aniketos_theme/theme_config.hpp"
#include "aniketos_ui/monotonic_clock.hpp"
#include "aniketos_ui/ui_color.hpp"
#include "external_symbols.hpp"
#include "homeui_top_nav_patch.hpp"
#include "hooked_funcs.hpp"
#include "x5guard/diag.hpp"

#include <aniketos/detour.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <string>
#include <vector>

namespace AniketosTheme::HomeTiles {

MonoClass *s_pui_widget_class = nullptr;
MonoClass *s_focus_settings_class = nullptr;
StringGetter s_get_test_id = nullptr;

namespace {

using AniketosUI::MonotonicMs;
using AniketosUI::NullableUIColor;
using AniketosUI::UIColor;

constexpr const char *kReactNamespace = "ReactNative.Views.UI3.View";
constexpr const char *kPuiNamespace = "Sce.PlayStation.PUI.UI3";
constexpr const char *kTileFocusTestId = "tile-item-focus-layer";
constexpr const char *kListItemPrefix = "fc-list-item-";
constexpr uint64_t kFrameIntervalMs = 50;
constexpr uint64_t kReassertMs = 1000;
constexpr size_t kMaxTrackedLayers = 1024;
constexpr size_t kMaxSeenLayers = 64;
constexpr size_t kMaxTouched = 32;
constexpr unsigned kSeenLayersResetInterval = 4096;

struct NullableFloat {
  uint8_t has_value;
  uint8_t padding[3];
  float value;
};
static_assert(sizeof(NullableFloat) == 8);

using ObjectGetter = MonoObject *(*)(MonoObject *);
using FocusColorSetter = void (*)(MonoObject *, NullableUIColor);
using ThemeColorSetter = void (*)(MonoObject *, UIColor);
using RadiusSetter = void (*)(MonoObject *, NullableFloat);
using OnUpdate = void (*)(MonoObject *);
using SyncRenderParam = void (*)(MonoObject *);
using ManagerSyncRenderParam = void (*)(MonoObject *, MonoObject *);

struct TrackedLayer {
  uint32_t handle = 0;
  bool tile = false;
};

ObjectGetter s_get_focus_settings = nullptr;
FocusColorSetter s_set_focus_image_color = nullptr;
FocusColorSetter s_set_line_color = nullptr;
MonoClassField *s_render_line_element_field = nullptr;
MonoClassField *s_render_area_element_field = nullptr;
ThemeColorSetter s_set_theme_color = nullptr;
ThemeColorSetter s_set_render_line_color = nullptr;
ThemeColorSetter s_set_render_area_color = nullptr;
RadiusSetter s_set_rounded_radius = nullptr;
OnUpdate s_on_update_original = nullptr;
SyncRenderParam s_sync_render_param_original = nullptr;
ManagerSyncRenderParam s_manager_sync_render_param_original = nullptr;
std::vector<TrackedLayer> s_layers;
uint64_t s_animation_started_ms = 0;
AnimationMode s_outline_animation_mode = AnimationMode::Count;
uint64_t s_last_frame_ms = 0;
uint64_t s_applied_look = 0;
uint64_t s_last_apply_ms = 0;
bool s_layer_added = false;
bool s_outline_was_enabled = false;
bool s_installed = false;

namespace Reflect = AniketosUI::Reflect;

template <typename Fn>
Fn method_thunk(MonoImage *image, MonoClass *klass, const char *name, int argc) {
  return reinterpret_cast<Fn>(Get_Address_of_Method(image, klass, name, argc));
}

bool outline_synced() {
  return g_settings.shell_tiles_outline_sync_background &&
         NativeShellBackground::ColorsSupported();
}

bool outline_enabled() {
  if (!(CustomizationOn() && g_settings.shell_tiles_outline_enabled))
    return false;
  return !outline_synced() || g_settings.shell_background_enabled;
}

ThemeConfig outline_config() {
  return outline_synced() ? ConfigFromSettings(g_settings)
                          : OutlineConfigFromSettings(g_settings);
}

RGB current_outline_color() {
  const uint64_t now = MonotonicMs();
  if (GlobalTheme::OwnsLook())
    return GlobalTheme::Color(now);
  const ThemeConfig config = outline_config();
  if (!s_animation_started_ms || config.animation != s_outline_animation_mode) {
    s_animation_started_ms = now;
    s_outline_animation_mode = config.animation;
  }
  const float elapsed =
      static_cast<float>(now - s_animation_started_ms) / 1000.0f;
  return EvaluateAnimation(config, elapsed).glow;
}

UIColor to_ui_color(RGB color, float alpha = 1.0f) {
  return {std::clamp(color.r, 0.0f, 1.0f), std::clamp(color.g, 0.0f, 1.0f),
          std::clamp(color.b, 0.0f, 1.0f), std::clamp(alpha, 0.0f, 1.0f), 0};
}

struct StockColour {
  bool known = false;
  UIColor value{1, 1, 1, 0, 0};
};

struct ElementTouch {
  bool coloured = false;
};

struct WidgetTouch {
  uint32_t handle = 0;
  ElementTouch line, area;
  bool dirty() const { return line.coloured || area.coloured; }
};

std::vector<WidgetTouch> s_touched;
StockColour s_stock_element;
StockColour s_stock_widget_line;
StockColour s_stock_widget_area;
const char *s_element_colour_getter = "get_ThemeColor";

void erase_touch(MonoObject *widget) {
  for (auto it = s_touched.begin(); it != s_touched.end(); ++it) {
    if (Reflect::Target(it->handle) == widget) {
      Reflect::Release(it->handle);
      s_touched.erase(it);
      return;
    }
  }
}

WidgetTouch *touch_of(MonoObject *widget, bool create) {
  WidgetTouch *touch = find_live(s_touched, widget);
  if (touch || !create || s_touched.size() >= kMaxTouched)
    return touch;
  const uint32_t handle = weak_handle(widget);
  if (!handle)
    return nullptr;
  s_touched.push_back({});
  s_touched.back().handle = handle;
  return &s_touched.back();
}

void learn(StockColour &stock, MonoObject *object, const char *getter) {
  if (stock.known)
    return;
  MonoObject *boxed = nullptr;
  if (Reflect::Call(object, getter, 0, nullptr, &boxed) && boxed &&
      mono_object_unbox) {
    if (void *raw = mono_object_unbox(boxed)) {
      std::memcpy(&stock.value, raw, sizeof(UIColor));
      stock.known = true;
    }
  }
}

void paint_element(MonoObject *render_widget, MonoObject *element, bool on,
                   UIColor color, ElementTouch &touch,
                   ThemeColorSetter widget_setter, StockColour &widget_stock,
                   const char *widget_getter) {
  if (on && s_set_theme_color) {
    learn(s_stock_element, element, s_element_colour_getter);
    if (widget_setter) {
      learn(widget_stock, render_widget, widget_getter);
      widget_setter(render_widget, color);
    }
    s_set_theme_color(element, color);
    touch.coloured = true;
  } else if (touch.coloured) {
    if (widget_setter)
      widget_setter(render_widget, widget_stock.value);
    if (s_set_theme_color)
      s_set_theme_color(element, s_stock_element.value);
    touch.coloured = false;
  }
}

void element_fields(MonoObject *render_widget, MonoObject **line,
                    MonoObject **area) {
  *line = *area = nullptr;
  if (s_render_line_element_field)
    mono_field_get_value(render_widget, s_render_line_element_field, line);
  if (s_render_area_element_field)
    mono_field_get_value(render_widget, s_render_area_element_field, area);
}

void paint_frame(MonoObject *render_widget) {
  if (!render_widget || !shellui_hooks_are_ready() || !mono_field_get_value)
    return;
  if (!s_render_line_element_field || !s_render_area_element_field)
    return;
  WidgetTouch *touch = touch_of(render_widget, false);
  const bool outline = outline_enabled();
  if (!outline && !touch)
    return;
  MonoObject *line = nullptr;
  MonoObject *area = nullptr;
  element_fields(render_widget, &line, &area);
  if (!line && !area)
    return;
  if (!touch && !(touch = touch_of(render_widget, true)))
    return;
  const UIColor color = outline ? to_ui_color(current_outline_color())
                                : UIColor{1, 1, 1, 0, 0};
  if (line)
    paint_element(render_widget, line, outline, color, touch->line,
                  s_set_render_line_color, s_stock_widget_line,
                  "get_LineFilterColor");
  if (area)
    paint_element(render_widget, area, outline, color, touch->area,
                  s_set_render_area_color, s_stock_widget_area,
                  "get_AreaFilterColor");
  if (touch->dirty())
    return;
  erase_touch(render_widget);
}

void sync_render_param_hook(MonoObject *instance) {
  if (s_sync_render_param_original)
    s_sync_render_param_original(instance);
  paint_frame(instance);
}

void manager_sync_render_param_hook(MonoObject *manager,
                                    MonoObject *render_widget) {
  if (s_manager_sync_render_param_original)
    s_manager_sync_render_param_original(manager, render_widget);
  paint_frame(render_widget);
}

float focus_radius() {
  const float patched = homeui_tile_focus_radius();
  if (patched >= 0.0f)
    return patched;
  constexpr float kFocusScale = 168.0f / 106.0f;
  const int rounding = TileRoundingPercent();
  const float icon_radius =
      rounding < 0 ? 16.0f : std::round(rounding * 53 / 100.0f);
  return icon_radius * kFocusScale;
}

void apply_radius(MonoObject *settings) {
  if (!settings || !s_set_rounded_radius)
    return;
  const NullableFloat radius{1, {0, 0, 0}, focus_radius()};
  s_set_rounded_radius(settings, radius);
}

struct SeenLayer {
  MonoObject *widget;
  bool list_item;
};
SeenLayer s_seen_layers[kMaxSeenLayers];
size_t s_seen_count = 0;
unsigned s_updates_since_forget = 0;

bool seen_lately(MonoObject *widget) {
  if (++s_updates_since_forget >= kSeenLayersResetInterval) {
    s_updates_since_forget = 0;
    s_seen_count = 0;
  }
  for (size_t i = 0; i < s_seen_count; ++i) {
    if (s_seen_layers[i].widget != widget)
      continue;
    if (s_seen_layers[i].list_item) {
      static const std::string kListItem = kListItemPrefix;
      PanelTint::ApplyFocusHierarchy(widget, kListItem);
    }
    return true;
  }
  return false;
}

void register_layer(MonoObject *widget) {
  if (!widget || !s_get_test_id || !s_get_focus_settings || seen_lately(widget))
    return;
  MonoString *managed_id = s_get_test_id(widget);
  const std::string test_id = managed_id && managed_id->length > 0
                                  ? Mono_to_String(managed_id)
                                  : std::string();
  if (s_seen_count < kMaxSeenLayers)
    s_seen_layers[s_seen_count++] = {
        widget, test_id.rfind(kListItemPrefix, 0) == 0};
  SpaceSwitcherLabels::RememberFocusLayer(widget, test_id);
  PanelTint::ApplyFocusHierarchy(widget, test_id);
  MonoObject *settings = s_get_focus_settings(widget);
  SpaceSwitcherLabels::RememberFocusPadding(settings, test_id);
  if (!settings || find_live(s_layers, settings) ||
      s_layers.size() >= kMaxTrackedLayers)
    return;
  const uint32_t handle = weak_handle(settings);
  if (!handle)
    return;
  const bool tile = test_id == kTileFocusTestId;
  s_layers.push_back({handle, tile});
  s_layer_added = true;
  if (tile)
    apply_radius(settings);
}

void on_update_hook(MonoObject *instance) {
  if (s_on_update_original)
    s_on_update_original(instance);
  if (shellui_hooks_are_ready())
    register_layer(instance);
}

void apply_color(MonoObject *settings, UIColor line, bool line_on) {
  if (!settings || !s_set_focus_image_color || !s_set_line_color)
    return;
  NullableUIColor value{};
  if (line_on) {
    value.has_value = 1;
    value.value = line;
  }
  s_set_focus_image_color(settings, value);
  s_set_line_color(settings, value);
}

void install_shader_tint(MonoImage *pui) {
  MonoClass *render_widget =
      mono_class_from_name(pui, kPuiNamespace, "FocusRenderWidget");
  uint64_t sync = 0;
  {
    X5Guard::Diag::Probe probe;
    sync = Get_Address_of_Method(pui, render_widget, "SyncRenderParam", 0);
  }
  MonoClass *element = nullptr;
  const char *color_setter = "set_ThemeColor";
  const char *line_field = "lineFocusElement";
  const char *area_field = "areaFocusElement";
  void *hook = reinterpret_cast<void *>(&sync_render_param_hook);
  void **original =
      reinterpret_cast<void **>(&s_sync_render_param_original);
  const bool legacy = !sync;
  if (legacy) {
    MonoClass *manager =
        mono_class_from_name(pui, kPuiNamespace, "FocusRenderManager");
    sync = Get_Address_of_Method(pui, manager, "SyncRenderParam", 1);
    element = mono_class_from_name(pui, kPuiNamespace,
                                   "FocusElementRenderWidgetBase");
    color_setter = "set_FilterColor";
    line_field = "lineFocusWidget";
    area_field = "areaFocusWidget";
    hook = reinterpret_cast<void *>(&manager_sync_render_param_hook);
    original =
        reinterpret_cast<void **>(&s_manager_sync_render_param_original);
    s_set_render_line_color = method_thunk<ThemeColorSetter>(
        pui, render_widget, "set_LineFilterColor", 1);
    s_set_render_area_color = method_thunk<ThemeColorSetter>(
        pui, render_widget, "set_AreaFilterColor", 1);
  } else {
    element = mono_class_from_name(pui, kPuiNamespace, "FocusElement");
  }
  s_set_theme_color =
      method_thunk<ThemeColorSetter>(pui, element, color_setter, 1);
  if (mono_class_get_field_from_name && render_widget) {
    s_render_line_element_field =
        mono_class_get_field_from_name(render_widget, line_field);
    s_render_area_element_field =
        mono_class_get_field_from_name(render_widget, area_field);
  }
  const bool fields =
      s_render_line_element_field && s_render_area_element_field;
  X5Guard::Diag::Note(
      X5Guard::Diag::Kind::Field, "UI3.FocusRenderWidget line/area focus fields",
      fields, std::string("looked for ") + line_field + ", " + area_field);
  const bool installed =
      sync && s_set_theme_color && fields &&
      InstallDetour(sync, hook, original);
  if (legacy)
    s_element_colour_getter = "get_FilterColor";
  if (installed)
    return;
  X5Guard::Diag::FeatureOff(
      "HomeTiles",
      std::string("focus shader tint off, outline tint stays:") +
          (render_widget ? "" : " FocusRenderWidget") +
          (sync ? "" : " SyncRenderParam") +
          (s_set_theme_color ? "" : std::string(" ") + color_setter) +
          (fields ? "" : std::string(" ") + line_field + "/" + area_field) +
          (sync && s_set_theme_color && fields ? " detour" : ""));
}

}

void Install(MonoImage *react_pui, MonoImage *pui) {
  if (s_installed)
    return;
  X5Guard::Diag::Scope scope("HomeTiles");
  if (!react_pui || !pui) {
    X5Guard::Diag::FeatureOff("HomeTiles", !pui ? "PUI image not loaded"
                                                : "ReactPUI image not loaded");
    return;
  }
  MonoClass *react_focus_class =
      mono_class_from_name(react_pui, kReactNamespace, "ReactFocusLayer");
  s_pui_widget_class =
      mono_class_from_name(pui, kPuiNamespace, "Widget");
  s_focus_settings_class =
      mono_class_from_name(pui, kPuiNamespace, "FocusCustomSettings");
  s_get_test_id =
      method_thunk<StringGetter>(pui, s_pui_widget_class, "get_TestId", 0);
  s_get_focus_settings = method_thunk<ObjectGetter>(
      pui, s_pui_widget_class, "get_FocusCustomSettings", 0);
  s_set_focus_image_color = method_thunk<FocusColorSetter>(
      pui, s_focus_settings_class, "set_FocusImageFilterColor", 1);
  s_set_line_color = method_thunk<FocusColorSetter>(
      pui, s_focus_settings_class, "set_LineFilterColor", 1);
  s_set_rounded_radius = method_thunk<RadiusSetter>(
      pui, s_focus_settings_class, "set_RoundedCornerRadius", 1);
  const uint64_t update =
      Get_Address_of_Method(react_pui, react_focus_class, "OnUpdate", 0);
  const bool resolved =
      react_focus_class && s_pui_widget_class && s_focus_settings_class &&
      s_get_test_id && s_get_focus_settings && s_set_focus_image_color &&
      s_set_line_color && s_set_rounded_radius && update;
  if (!resolved) {
    X5Guard::Diag::FeatureOff(
        "HomeTiles",
        std::string("focus members missing:") +
            (react_focus_class ? "" : " ReactFocusLayer") +
            (s_pui_widget_class ? "" : " UI3.Widget") +
            (s_focus_settings_class ? "" : " FocusCustomSettings") +
            (s_get_test_id ? "" : " get_TestId") +
            (s_get_focus_settings ? "" : " get_FocusCustomSettings") +
            (s_set_focus_image_color ? "" : " set_FocusImageFilterColor") +
            (s_set_line_color ? "" : " set_LineFilterColor") +
            (s_set_rounded_radius ? "" : " set_RoundedCornerRadius") +
            (update ? "" : " ReactFocusLayer.OnUpdate"));
    return;
  }
  s_installed = InstallDetour(update,
                              reinterpret_cast<void *>(&on_update_hook),
                              reinterpret_cast<void **>(&s_on_update_original));
  if (!s_installed) {
    X5Guard::Diag::FeatureOff("HomeTiles",
                              "detour not installed: ReactFocusLayer.OnUpdate");
    return;
  }
  install_shader_tint(pui);
}

void Tick() {
  if (!s_installed || s_layers.empty())
    return;
  const uint64_t now = MonotonicMs();
  if (s_last_frame_ms && now - s_last_frame_ms < kFrameIntervalMs)
    return;
  s_last_frame_ms = now;
  const bool outline = outline_enabled();
  const UIColor color = outline ? to_ui_color(current_outline_color())
                                : UIColor{1, 1, 1, 0, 0};
  const float radius = focus_radius();
  uint64_t look = outline ? 1u : 0u;
  for (const float value : {color.r, color.g, color.b, color.a, radius}) {
    look ^= static_cast<uint64_t>(std::lround(value * 255.0f));
    look *= 1099511628211ULL;
  }
  if (look == s_applied_look && !s_layer_added &&
      now - s_last_apply_ms < kReassertMs)
    return;
  s_applied_look = look;
  s_last_apply_ms = now;
  s_layer_added = false;
  visit_live(s_layers, [&](const TrackedLayer &layer, MonoObject *settings) {
    if (layer.tile)
      apply_radius(settings);
    if (outline || s_outline_was_enabled)
      apply_color(settings, color, outline);
    return false;
  });
  s_outline_was_enabled = outline;
}

}
