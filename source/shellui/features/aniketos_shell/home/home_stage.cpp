#include "home_video_internal.hpp"

#include "aniketos_shell/core/host_scene.hpp"
#include "aniketos_theme/customization.hpp"
#include "aniketos_ui/monotonic_clock.hpp"
#include "aniketos_ui/pui_primitives.hpp"
#include "aniketos_ui/ui_color.hpp"
#include "hooked_funcs.hpp"
#include "x5guard/diag.hpp"
#include <algorithm>
#include <cstring>

namespace HomeVideo {

MonoMethod *overload_of(MonoClass *klass, const char *name, int parameters,
                        const char *type_text) {
  void *iter = nullptr;
  while (MonoMethod *method = mono_class_get_methods(klass, &iter)) {
    if (std::strcmp(mono_method_get_name(method), name))
      continue;
    MonoMethodSignature *signature = mono_method_signature(method);
    if (!signature ||
        static_cast<int>(mono_signature_get_param_count(signature)) !=
            parameters)
      continue;
    void *param_iter = nullptr;
    while (MonoType *type = mono_signature_get_params(signature, &param_iter)) {
      char *text = mono_type_get_name(type);
      const bool match = text && std::strstr(text, type_text);
      if (text && mono_free)
        mono_free(text);
      if (match)
        return method;
    }
  }
  return nullptr;
}

bool invoke(MonoObject *object, MonoMethod *method, void **arguments,
            MonoObject **result) {
  if (!object || !method)
    return false;
  MonoObject *exception = nullptr;
  MonoObject *value = mono_runtime_invoke(method, object, arguments, &exception);
  if (result)
    *result = value;
  return !exception;
}

bool call(MonoObject *object, const char *name, int parameters,
          void **arguments, MonoObject **result) {
  if (!object)
    return false;
  return invoke(object, Reflect::MethodOf(object, name, parameters), arguments,
                result);
}

MonoObject *object_property(MonoObject *object, const char *getter) {
  MonoObject *value = nullptr;
  return invoke(object, Reflect::MethodOf(object, getter, 0), nullptr, &value)
             ? value
             : nullptr;
}

MonoObject *make(MonoClass *klass) {
  if (!klass || !mono_class_get_method_from_name(klass, ".ctor", 0))
    return nullptr;
  MonoObject *object = mono_object_new(mono_domain_get(), klass);
  if (object)
    mono_runtime_object_init(object);
  return object;
}

MonoClass *ui3_class(const char *name) {
  MonoImage *pui = getDLLimage("Sce.PlayStation.PUI.dll");
  return pui ? mono_class_from_name(pui, "Sce.PlayStation.PUI.UI3", name)
             : nullptr;
}

ScreenSize size_of(MonoObject *root, ScreenSize size) {
  Reflect::FloatProperty(root, "get_Width", &size.width);
  Reflect::FloatProperty(root, "get_Height", &size.height);
  if (size.width < 1.0f || size.height < 1.0f)
    return {1920.0f, 1080.0f};
  return size;
}

bool prepare_layer(MonoObject *widget, ScreenSize size, const char *name,
                   const char *scale) {
  void *width_arguments[1] = {&size.width};
  void *height_arguments[1] = {&size.height};
  void *name_arguments[1] = {mono_string_new(mono_domain_get(), name)};
  bool no = false;
  void *focus_arguments[1] = {&no};
  bool ok = call(widget, "set_Width", 1, width_arguments);
  ok &= call(widget, "set_Height", 1, height_arguments);
  ok &= call(widget, "set_Name", 1, name_arguments);
  if (scale)
    set_scale(widget, scale);
  if (Reflect::MethodOf(widget, "set_Focusable", 1))
    ok &= call(widget, "set_Focusable", 1, focus_arguments);
  return ok;
}

void set_scale(MonoObject *widget, const char *member) {
  int32_t scale = 0;
  if (Reflect::EnumValue(ui3_class("ImageScaleType"), member, &scale)) {
    void *arguments[1] = {&scale};
    call(widget, "set_ImageScaleType", 1, arguments);
  }
}

bool put_first(MonoObject *root, MonoObject *widget) {
  MonoObject *first = object_property(root, "get_FirstChild");
  if (first == widget)
    return true;
  if (object_property(widget, "get_Parent"))
    call(widget, "RemoveFromParent", 0);
  first = object_property(root, "get_FirstChild");
  if (!first) {
    void *arguments[1] = {widget};
    return call(root, "AppendChild", 1, arguments);
  }
  void *arguments[2] = {widget, first};
  return call(root, "InsertChildBelow", 2, arguments);
}

void remove_widget(MonoObject *widget) {
  if (!widget || HomeScene::IsDisposed(widget))
    return;
  call(widget, "RemoveFromParent", 0);
  call(widget, "Dispose", 0);
}

namespace {

using AniketosShell::FocusLayer;

constexpr const char *kStageName = "id_aniketos_home_stage";
constexpr const char *kFadeName = "id_aniketos_home_fade";
constexpr float kFadeSeconds = 0.30f;
uint32_t s_stage = 0;
uint32_t s_fade = 0;
float s_fade_opacity = 0.0f;
float s_fade_target = 0.0f;
uint64_t s_fade_last_ms = 0;
int s_stage_retry_at = 0;
bool s_shown = true;
float s_stage_opacity = 1.0f;
bool s_stage_visible = true;
FocusLayer s_focus = FocusLayer::Unknown;
int s_focus_frame = 0;

MonoObject *background_root() {
  MonoImage *image = getDLLimage("Sce.Vsh.ShellUI.BGLayer.dll");
  MonoClass *plugin_class =
      image ? mono_class_from_name(image, "Sce.Vsh.ShellUI.BGLayer",
                                   "BGLayerPlugin")
            : nullptr;
  MonoObject *plugin =
      plugin_class ? Get_Property<MonoObject *>(plugin_class, nullptr, "Instance")
                   : nullptr;
  MonoObject *root = object_property(plugin, "get_RootWidget");
  return root && !HomeScene::IsDisposed(root) ? root : nullptr;
}

void remove_stale(MonoObject *root) {
  MonoObject *child = object_property(root, "get_FirstChild");
  for (int guard = 0; child && guard < 64; ++guard) {
    MonoObject *next = object_property(child, "get_NextSibling");
    if (HomeScene::PropertyText(child, "Name") == kStageName)
      remove_widget(child);
    child = next;
  }
}

MonoObject *fade_widget(MonoObject *root) {
  MonoObject *widget = Reflect::Target(s_fade);
  if (widget && HomeScene::IsDisposed(widget)) {
    AniketosUI::Pui::Disown(widget);
    Reflect::Release(s_fade);
    widget = nullptr;
  }
  if (widget)
    return widget;
  if (!root)
    return nullptr;
  MonoClass *panel_class = ui3_class("Panel");
  if (!panel_class)
    return nullptr;
  widget = make(panel_class);
  if (!widget)
    return nullptr;
  if (!prepare_layer(widget, size_of(root), kFadeName)) {
    remove_widget(widget);
    return nullptr;
  }
  AniketosUI::Pui::Adopt(widget);
  AniketosUI::UIColor black{0.0f, 0.0f, 0.0f, 1.0f, 0};
  void *color_arguments[1] = {&black};
  if (!call(widget, "set_BackgroundColor", 1, color_arguments)) {
    AniketosUI::Pui::Disown(widget);
    remove_widget(widget);
    return nullptr;
  }
  float opacity = 0.0f;
  bool hidden = false;
  void *opacity_arguments[1] = {&opacity};
  void *visible_arguments[1] = {&hidden};
  call(widget, "set_Opacity", 1, opacity_arguments);
  call(widget, "set_Visible", 1, visible_arguments);
  void *append_arguments[1] = {widget};
  if (!call(root, "AppendChild", 1, append_arguments)) {
    AniketosUI::Pui::Disown(widget);
    remove_widget(widget);
    return nullptr;
  }
  s_fade = mono_gchandle_new(widget, true);
  return widget;
}

void raise_fade() {
  MonoObject *root = stage();
  MonoObject *widget = fade_widget(root);
  if (!root || !widget)
    return;
  if (object_property(widget, "get_Parent"))
    call(widget, "RemoveFromParent", 0);
  void *arguments[1] = {widget};
  call(root, "AppendChild", 1, arguments);
}

void fade_to_black_impl(bool black) {
  s_fade_target = black ? 1.0f : 0.0f;
  if (black)
    raise_fade();
}

bool fade_black_impl() {
  if (s_fade_target <= 0.0f)
    return false;
  if (s_fade_opacity >= 0.999f)
    return true;
  MonoObject *widget = Reflect::Target(s_fade);
  return !widget || HomeScene::IsDisposed(widget);
}

void reset_fade_impl() {
  s_fade_target = 0.0f;
  s_fade_opacity = 0.0f;
  s_fade_last_ms = 0;
  MonoObject *widget = Reflect::Target(s_fade);
  if (!widget || HomeScene::IsDisposed(widget)) {
    AniketosUI::Pui::Disown(widget);
    Reflect::Release(s_fade);
    return;
  }
  float opacity = 0.0f;
  bool hidden = false;
  void *opacity_arguments[1] = {&opacity};
  void *visible_arguments[1] = {&hidden};
  call(widget, "set_Opacity", 1, opacity_arguments);
  call(widget, "set_Visible", 1, visible_arguments);
}

void tick_fade_impl() {
  const bool fading = s_fade_target != s_fade_opacity;
  if (!fading) {
    s_fade_last_ms = 0;
    return;
  }
  MonoObject *widget = fade_widget(stage());
  if (!widget) {
    s_fade_opacity = s_fade_target;
    s_fade_last_ms = 0;
    return;
  }
  const uint64_t now = AniketosUI::MonotonicMs();
  if (s_fade_last_ms == 0)
    s_fade_last_ms = now;
  const float dt = std::min(
      static_cast<float>(now - s_fade_last_ms) / 1000.0f, 0.1f);
  s_fade_last_ms = now;
  const float step = dt / kFadeSeconds;
  if (s_fade_target > s_fade_opacity)
    s_fade_opacity = std::min(s_fade_target, s_fade_opacity + step);
  else
    s_fade_opacity = std::max(s_fade_target, s_fade_opacity - step);
  bool visible = s_fade_opacity > 0.0f || s_fade_target > 0.0f;
  float opacity = s_fade_opacity;
  void *opacity_arguments[1] = {&opacity};
  void *visible_arguments[1] = {&visible};
  call(widget, "set_Visible", 1, visible_arguments);
  call(widget, "set_Opacity", 1, opacity_arguments);
  if (!visible) {
    s_fade_last_ms = 0;
    s_fade_opacity = 0.0f;
  }
}

bool home_in_sight() {
  MonoObject *home = HomeScene::Root();
  float opacity = 1.0f;
  return home && (!Reflect::FloatProperty(home, "get_FinalOpacity", &opacity) ||
                  opacity > 0.05f);
}

} 

void fade_to_black(bool black) { fade_to_black_impl(black); }
bool fade_black() { return fade_black_impl(); }
void reset_fade() { reset_fade_impl(); }
void tick_fade() { tick_fade_impl(); }

MonoObject *stage() {
  MonoObject *panel = Reflect::Target(s_stage);
  if (panel && !HomeScene::IsDisposed(panel))
    return panel;
  AniketosUI::Pui::Disown(panel);
  Reflect::Release(s_stage);
  if (frame_count < s_stage_retry_at)
    return nullptr;
  MonoObject *root = background_root();
  MonoClass *panel_class = ui3_class("Panel");
  if (!root || !panel_class)
    return nullptr;
  remove_stale(root);
  panel = make(panel_class);
  const ScreenSize size = size_of(root, {0.0f, 0.0f});
  bool ok = panel != nullptr;
  if (ok) {
    ok = prepare_layer(panel, size, kStageName);
    if (ok) {
      void *arguments[1] = {panel};
      ok = call(root, "AppendChild", 1, arguments);
    }
  }
  if (!ok) {
    if (panel)
      remove_widget(panel);
    X5Guard::Diag::Note(X5Guard::Diag::Kind::Other,
                        "BGLayerPlugin root: stage panel", false,
                        panel ? "panel made, not prepared or appended"
                              : "UI3.Panel not made",
                        "HomeStage");
    s_stage_retry_at = frame_count + 600;
    return nullptr;
  }
  AniketosUI::UIColor clear{0.0f, 0.0f, 0.0f, 0.0f, 0};
  void *color_arguments[1] = {&clear};
  call(panel, "set_BackgroundColor", 1, color_arguments);
  AniketosUI::Pui::Adopt(panel);
  s_stage = mono_gchandle_new(panel, true);
  s_stage_opacity = 1.0f;
  s_stage_visible = true;
  return panel;
}

bool stage_wanted() { return s_shown; }

void tick_stage() {
  MonoObject *panel = Reflect::Target(s_stage);
  if (!panel || HomeScene::IsDisposed(panel)) {
    AniketosUI::Pui::Disown(panel);
    Reflect::Release(s_stage);
    return;
  }
  const FocusLayer focus = AniketosShell::CurrentFocusLayer();
  if (focus != s_focus) {
    s_focus = focus;
    s_focus_frame = frame_count;
  }
  const bool wanted =
      focus == FocusLayer::TopMenu ||
      (focus == FocusLayer::ShellApp && AniketosTheme::CustomizationOn() &&
       g_settings.home_background_global) ||
      (focus == FocusLayer::Unknown && home_in_sight());
  s_shown = wanted;
  float opacity = s_stage_opacity;
  if (wanted) {
    opacity = std::min(1.0f, opacity + 1.0f / 30.0f);
  } else if (focus == FocusLayer::ShellApp) {
    if (frame_count - s_focus_frame >= 9)
      opacity = std::max(0.0f, opacity - 1.0f / 60.0f);
  } else {
    opacity = std::max(0.0f, opacity - 1.0f / 45.0f);
  }
  if (opacity == s_stage_opacity && (opacity > 0.0f) == s_stage_visible)
    return;
  bool visible = opacity > 0.0f;
  if (visible != s_stage_visible) {
    void *arguments[1] = {&visible};
    call(panel, "set_Visible", 1, arguments);
    s_stage_visible = visible;
  }
  void *opacity_arguments[1] = {&opacity};
  call(panel, "set_Opacity", 1, opacity_arguments);
  s_stage_opacity = opacity;
}

}
