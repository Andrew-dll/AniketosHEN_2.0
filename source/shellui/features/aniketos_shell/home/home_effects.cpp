#include "home_video_internal.hpp"

#include "aniketos_shell/core/embedded_assets.hpp"
#include "aniketos_ui/pui_primitives.hpp"
#include "aniketos_ui/ui_color.hpp"
#include "shellui_types.hpp"
#include "x5guard/diag.hpp"
#include <algorithm>
#include <cstdio>
#include <string>

namespace HomeVideo {
namespace {

enum Effect { kDim, kHaze, kVignette, kEdges, kEffectCount };
constexpr const char *kEffectNames[kEffectCount] = {"dim", "haze", "vignette",
                                                    "edges"};
constexpr float kDimOpacity = 0.85f;
constexpr float kHazeOpacity = 0.5f;

struct EffectLayer {
  uint32_t widget = 0;
  int applied = -1;
  int failed = -1;
};
EffectLayer s_effect_layers[kEffectCount];
bool s_raise_effects = false;

int effect_strength(int effect) {
  int strength = 0;
  switch (effect) {
  case kDim:
    strength = g_settings.home_bg_dim;
    break;
  case kHaze:
    strength = g_settings.home_bg_haze;
    break;
  case kVignette:
    strength = g_settings.home_bg_vignette;
    break;
  case kEdges:
    strength = g_settings.home_bg_edges;
    break;
  default:
    break;
  }
  return std::clamp(strength, 0, 100);
}

void drop_effect(int effect) {
  EffectLayer &layer = s_effect_layers[effect];
  MonoObject *widget = Reflect::Target(layer.widget);
  remove_widget(widget);
  AniketosUI::Pui::Disown(widget);
  Reflect::Release(layer.widget);
  layer.applied = -1;
  layer.failed = -1;
}

MonoObject *build_effect(MonoObject *root, int effect) {
  const bool picture = effect == kVignette || effect == kEdges;
  MonoObject *widget = make(ui3_class(picture ? "ImageBox" : "Panel"));
  if (!widget)
    return nullptr;
  s_effect_layers[effect].widget = mono_gchandle_new(widget, true);
  char name[48];
  std::snprintf(name, sizeof(name), "id_aniketos_home_%s",
                kEffectNames[effect]);
  if (!prepare_layer(widget, size_of(root), name))
    return nullptr;

  if (picture) {
    const char *path = HomeEffectImagePath(effect == kVignette
                                               ? HomeEffectImage::Vignette
                                               : HomeEffectImage::Edges);
    if (!path || !path[0] || !load_image(widget, path))
      return nullptr;
    set_scale(widget, "Stretch");
    return widget;
  }

  AniketosUI::Pui::Adopt(widget);
  AniketosUI::UIColor color{0.0f, 0.0f, 0.0f, 1.0f, 0};
  void *color_arguments[1] = {&color};
  if (!call(widget, "set_BackgroundColor", 1, color_arguments))
    return nullptr;
  return widget;
}

void apply_effect(MonoObject *widget, int effect, int strength) {
  const float amount = strength / 100.0f;
  const float effect_opacity = effect == kDim    ? kDimOpacity
                               : effect == kHaze ? kHazeOpacity
                                                 : 1.0f;
  float opacity = amount * effect_opacity;
  void *opacity_arguments[1] = {&opacity};
  call(widget, "set_Opacity", 1, opacity_arguments);
}

void place_above(MonoObject *root, MonoObject *below, MonoObject *widget) {
  if (object_property(widget, "get_Parent") == root &&
      object_property(below, "get_NextSibling") == widget)
    return;
  if (object_property(widget, "get_Parent"))
    call(widget, "RemoveFromParent", 0);
  MonoObject *next = object_property(below, "get_NextSibling");
  if (!next) {
    void *arguments[1] = {widget};
    call(root, "AppendChild", 1, arguments);
    return;
  }
  void *arguments[2] = {widget, next};
  call(root, "InsertChildBelow", 2, arguments);
}

}

void raise_effects() { s_raise_effects = true; }

void tick_effects(MonoObject *base) {
  static MonoObject *placed_above = nullptr;
  MonoObject *root = base ? object_property(base, "get_Parent") : nullptr;
  const bool shown = base && root && !HomeScene::IsDisposed(root) &&
                     !HomeScene::IsDisposed(base);
  bool place = slow_tick || s_raise_effects || base != placed_above;
  placed_above = base;
  MonoObject *below = base;
  for (int effect = 0; effect < kEffectCount; ++effect) {
    EffectLayer &layer = s_effect_layers[effect];
    const int strength = shown ? effect_strength(effect) : 0;
    MonoObject *widget = Reflect::Target(layer.widget);
    if (widget && HomeScene::IsDisposed(widget)) {
      drop_effect(effect);
      widget = nullptr;
    }
    if (strength == 0) {
      if (layer.widget)
        drop_effect(effect);
      layer.failed = -1;
      continue;
    }
    if (strength == layer.failed)
      continue;
    if (!widget) {
      X5Guard::Diag::Scope scope("HomeEffects");
      widget = build_effect(root, effect);
      if (!widget) {
        X5Guard::Diag::FeatureOff(
            "HomeEffects",
            std::string(kEffectNames[effect]) + " layer could not be made");
        drop_effect(effect);
        layer.failed = strength;
        continue;
      }
      layer.failed = -1;
      place = true;
    }
    if (layer.applied != strength) {
      apply_effect(widget, effect, strength);
      layer.applied = strength;
    }
    if (s_raise_effects && object_property(widget, "get_Parent"))
      call(widget, "RemoveFromParent", 0);
    if (place)
      place_above(root, below, widget);
    below = widget;
  }
  s_raise_effects = false;
}

}
