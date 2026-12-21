#include "aniketos_shell/system_ui/devkit_overlay.hpp"

#include "aniketos_shell/core/host_scene.hpp"
#include "aniketos_ui/home_scene.hpp"
#include "aniketos_ui/mono_reflect.hpp"
#include "aniketos_ui/ui_color.hpp"
#include "hooked_funcs.hpp"
#include "x5guard/diag.hpp"
#include <string>

namespace DevkitOverlay {
namespace {

namespace Reflect = AniketosUI::Reflect;

constexpr const char *kOverlayName = "id_anivsh_devkit_overlay";
constexpr const char *kExpiredText =
    "This DevKit/TestKit is Expired. See Activation Guide on DevNet.";
constexpr float kExpiredRed = 0.86f;
constexpr float kExpiredInset = 24.0f;
constexpr int kUpdateIntervalFrames = 60 * 30;
constexpr int kRetryIntervalFrames = 600;

MonoClass *s_view_class = nullptr;
MonoMethod *s_view_constructor = nullptr;
MonoMethod *s_create_devkit_panel = nullptr;
MonoMethod *s_create_expired_panel = nullptr;
MonoMethod *s_update_panel = nullptr;
MonoClassField *s_info_panel_field = nullptr;
MonoClassField *s_expired_panel_field = nullptr;
MonoClassField *s_trial_panel_field = nullptr;
MonoClassField *s_expired_label_field = nullptr;
using ObjectGetter = MonoObject *(*)(MonoObject *);
ObjectGetter s_get_parent = nullptr;

uint32_t s_view = 0;
uint32_t s_root = 0;
int s_frame = 0;
int s_next_update_frame = 0;
int s_retry_frame = 0;
bool s_refresh = true;
bool s_building = false;

bool invoke(MonoObject *object, MonoMethod *method) {
  MonoObject *exception = nullptr;
  mono_runtime_invoke(method, object, nullptr, &exception);
  return exception == nullptr;
}

MonoObject *live_field(MonoObject *object, MonoClassField *field) {
  MonoObject *value = nullptr;
  if (object && field)
    mono_field_get_value(object, field, &value);
  return value && !AniketosUI::HomeScene::IsDisposed(value) ? value : nullptr;
}

void set_visible(MonoObject *widget, bool visible) {
  if (!widget)
    return;
  void *arguments[1] = {&visible};
  Reflect::Call(widget, "set_Visible", 1, arguments);
}

void set_opacity(MonoObject *widget, float opacity) {
  void *arguments[1] = {&opacity};
  Reflect::Call(widget, "set_Opacity", 1, arguments);
}

std::string label_text(MonoObject *label) {
  MonoObject *value = nullptr;
  if (!Reflect::Call(label, "get_Text", 0, nullptr, &value))
    return {};
  return Mono_to_String(reinterpret_cast<MonoString *>(value));
}

bool overlay_wanted() {
  return g_settings.devkit_overlay_info || g_settings.devkit_overlay_expired;
}

void drop_view() {
  if (MonoObject *view = Reflect::Target(s_view)) {
    if (!AniketosUI::HomeScene::IsDisposed(view)) {
      Reflect::Call(view, "RemoveFromParent", 0);
      Reflect::Call(view, "Dispose", 0);
    }
  }
  Reflect::Release(s_view);
  Reflect::Release(s_root);
}

MonoObject *ensure_view() {
  MonoObject *root = AniketosUI::HomeScene::Root();
  MonoObject *existing = Reflect::Target(s_view);
  if (existing &&
      (AniketosUI::HomeScene::IsDisposed(existing) ||
       Reflect::Target(s_root) != root)) {
    drop_view();
    existing = nullptr;
  }
  if (existing || !root || s_frame < s_retry_frame)
    return existing;
  s_retry_frame = s_frame + kRetryIntervalFrames;
  MonoObject *created = mono_object_new(mono_domain_get(), s_view_class);
  if (!created)
    return nullptr;
  s_building = true;
  const bool constructed = invoke(created, s_view_constructor);
  bool built = false;
  if (constructed) {
    MonoString *name = mono_string_new(mono_domain_get(), kOverlayName);
    Reflect::Call(created, "set_Name", 1, reinterpret_cast<void **>(&name));
    built = invoke(created, s_create_devkit_panel) &&
            invoke(created, s_create_expired_panel);
  }
  s_building = false;
  if (!constructed)
    return nullptr;
  if (!built ||
      !Reflect::Call(root, "AppendChild", 1,
                     reinterpret_cast<void **>(&created))) {
    Reflect::Call(created, "Dispose", 0);
    return nullptr;
  }
  s_view = mono_gchandle_new(created, 1);
  Reflect::Hold(s_root, root);
  s_next_update_frame = s_frame;
  s_refresh = true;
  return created;
}

void show_expired(MonoObject *panel, MonoObject *label) {
  set_opacity(panel, 1.0f);
  if (!label)
    return;
  if (label_text(label) != kExpiredText) {
    AniketosUI::UIColor red{kExpiredRed, 0.0f, 0.0f, kExpiredRed, 0};
    void *color[1] = {&red};
    Reflect::Call(panel, "set_BackgroundColor", 1, color);
    MonoString *text = mono_string_new(mono_domain_get(), kExpiredText);
    Reflect::Call(label, "set_Text", 1, reinterpret_cast<void **>(&text));
  }
  float text_width = 0.0f;
  float width = 0.0f;
  float screen_width = 1920.0f;
  if (!Reflect::FloatProperty(label, "get_Width", &text_width) ||
      text_width <= 0.0f)
    return;
  Reflect::FloatProperty(panel, "get_Width", &width);
  Reflect::FloatProperty(AniketosUI::HomeScene::Root(), "get_Width",
                         &screen_width);
  float wanted_width = text_width + 2.0f * kExpiredInset;
  if (width == wanted_width)
    return;
  float x = (screen_width - wanted_width) * 0.5f;
  void *width_argument[1] = {&wanted_width};
  void *x_argument[1] = {&x};
  Reflect::Call(panel, "set_Width", 1, width_argument);
  Reflect::Call(panel, "set_X", 1, x_argument);
}

}

void Install() {
  X5Guard::Diag::Scope scope("DevkitOverlay");
  MonoImage *image = getDLLimage("Sce.Vsh.ShellUI.ReactNativeShellApp.dll");
  s_view_class =
      image ? mono_class_from_name(image,
                                   "ReactNative.Components.ShellUI.HomeUI",
                                   "DebugInfoView")
            : nullptr;
  X5Guard::Diag::Note(
      X5Guard::Diag::Kind::Class,
      "ReactNative.Components.ShellUI.HomeUI.DebugInfoView",
      s_view_class != nullptr,
      image ? "" : "Sce.Vsh.ShellUI.ReactNativeShellApp.dll not loaded");
  if (s_view_class) {
    s_view_constructor =
        mono_class_get_method_from_name(s_view_class, ".ctor", 0);
    s_create_devkit_panel =
        mono_class_get_method_from_name(s_view_class, "createDevKitPanel", 0);
    s_create_expired_panel =
        mono_class_get_method_from_name(s_view_class, "createExpiredPanel", 0);
    s_update_panel =
        mono_class_get_method_from_name(s_view_class, "updateDevKitPanel", 0);
    s_info_panel_field =
        mono_class_get_field_from_name(s_view_class, "m_panel");
    s_expired_panel_field =
        mono_class_get_field_from_name(s_view_class, "m_panel_expired");
    s_trial_panel_field =
        mono_class_get_field_from_name(s_view_class, "m_panel_expiredpup");
    s_expired_label_field =
        mono_class_get_field_from_name(s_view_class, "m_label_expiredtext");
    MonoMethod *parent = Reflect::MethodOf(s_view_class, "get_Parent", 0);
    s_get_parent =
        parent ? reinterpret_cast<ObjectGetter>(mono_compile_method(parent))
               : nullptr;
  }
  const bool ready = s_view_constructor && s_create_devkit_panel &&
                     s_create_expired_panel && s_update_panel &&
                     s_info_panel_field && s_expired_panel_field &&
                     s_expired_label_field;
  if (!ready && s_view_class) {
    std::string missing;
    const struct {
      const void *member;
      const char *name;
    } members[] = {{s_view_constructor, ".ctor/0"},
                   {s_create_devkit_panel, "createDevKitPanel/0"},
                   {s_create_expired_panel, "createExpiredPanel/0"},
                   {s_update_panel, "updateDevKitPanel/0"},
                   {s_info_panel_field, "m_panel"},
                   {s_expired_panel_field, "m_panel_expired"},
                   {s_expired_label_field, "m_label_expiredtext"}};
    for (const auto &member : members) {
      if (member.member)
        continue;
      if (!missing.empty())
        missing += ", ";
      missing += member.name;
    }
    X5Guard::Diag::Note(X5Guard::Diag::Kind::Method, "DebugInfoView members",
                        false, "missing: " + missing);
  }
  if (!ready) {
    X5Guard::Diag::FeatureOff(
        "DevkitOverlay",
        s_view_class ? "DebugInfoView members missing"
                     : "DebugInfoView class missing");
    s_view_class = nullptr;
  }
}

void Refresh() { s_refresh = true; }

bool Owns(MonoObject *widget) {
  if (s_building)
    return true;
  MonoObject *view = s_view ? Reflect::Target(s_view) : nullptr;
  for (int depth = 0; view && widget && depth < 3; ++depth) {
    if (widget == view)
      return true;
    widget = s_get_parent ? s_get_parent(widget) : nullptr;
  }
  return false;
}

void Tick() {
  ++s_frame;
  if (!s_view_class)
    return;
  if (!overlay_wanted()) {
    if (s_view)
      drop_view();
    return;
  }
  MonoObject *widget = ensure_view();
  if (!widget)
    return;
  if (s_frame >= s_next_update_frame) {
    s_next_update_frame = s_frame + kUpdateIntervalFrames;
    invoke(widget, s_update_panel);
  }
  MonoObject *info = live_field(widget, s_info_panel_field);
  MonoObject *expired = live_field(widget, s_expired_panel_field);
  if (s_refresh) {
    s_refresh = false;
    set_visible(info, g_settings.devkit_overlay_info);
    set_visible(expired, g_settings.devkit_overlay_expired);
    set_visible(live_field(widget, s_trial_panel_field), false);
  }
  if (g_settings.devkit_overlay_expired && expired &&
      AniketosShell::CurrentFocusLayer() != AniketosShell::FocusLayer::Game)
    show_expired(expired, live_field(widget, s_expired_label_field));
}

}
