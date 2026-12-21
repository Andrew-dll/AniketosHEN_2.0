#include "aniketos_shell/core/host_scene.hpp"

#include "aniketos_ui/home_scene.hpp"
#include "aniketos_ui/mono_property_cache.hpp"
#include "aniketos_ui/mono_reflect.hpp"
#include "hooked_funcs.hpp"
#include "x5guard/diag.hpp"

#include <cstdint>

namespace AniketosShell {
namespace {

struct Candidate {
  const char *path;
  bool selectable;
};

constexpr Candidate kCandidates[] = {
    {"SystemOverlay", true}, {"Notification", false},
    {"SystemFG", false},     {"PSMenu", false},
    {"Impose", false},       {"Game", true},
};

MonoDomain *calling_domain() {
  MonoDomain *domain = mono_domain_get ? mono_domain_get() : nullptr;
  return domain ? domain : Root_Domain;
}

MonoClassField *s_focus_field = nullptr;
MonoVTable *s_focus_vtable = nullptr;
MonoVTable *s_game_vtable = nullptr;
int32_t s_focus_game = -1;
int32_t s_focus_top_menu = -1;
int32_t s_focus_shell_app = -1;

bool resolve_focus_layer() {
  using AniketosUI::Reflect::EnumValue;
  X5Guard::Diag::Scope scope("FocusLayer");
  MonoImage *app_system = getDLLimage("Sce.Vsh.ShellUI.AppSystem.dll");
  MonoClass *manager =
      app_system ? mono_class_from_name(app_system, "Sce.Vsh.ShellUI.AppSystem",
                                        "LayerManager")
                 : nullptr;
  MonoClass *layers = AniketosUI::Reflect::NestedClass(manager, "FocusLayer");
  s_focus_field =
      manager ? mono_class_get_field_from_name(manager, "s_curFocusLayer")
              : nullptr;
  X5Guard::Diag::Note(X5Guard::Diag::Kind::Class,
                      "Sce.Vsh.ShellUI.AppSystem.LayerManager",
                      manager != nullptr,
                      app_system ? "" : "Sce.Vsh.ShellUI.AppSystem.dll not loaded");
  X5Guard::Diag::Note(X5Guard::Diag::Kind::Field,
                      "LayerManager.s_curFocusLayer", s_focus_field != nullptr);
  MonoDomain *domain = calling_domain();
  MonoVTable *vtable =
      s_focus_field && mono_class_vtable && domain
          ? mono_class_vtable(domain, manager)
          : nullptr;
  const bool game = vtable && EnumValue(layers, "Game", &s_focus_game);
  const bool values = game && EnumValue(layers, "TopMenu", &s_focus_top_menu) &&
                      EnumValue(layers, "ShellApp", &s_focus_shell_app);
  if (game)
    s_game_vtable = vtable;
  if (values)
    s_focus_vtable = vtable;
  else
    X5Guard::Diag::FeatureOff("FocusLayer",
                              vtable ? "LayerManager.FocusLayer members missing"
                                     : "LayerManager.s_curFocusLayer not readable");
  return s_focus_vtable && s_game_vtable;
}

void ensure_focus_resolved() {
  static bool resolved = false;
  if (!resolved)
    resolved = resolve_focus_layer();
}

}

bool HostScene::Initialize(MonoImage *app_system, MonoImage *pui) {
  X5Guard::Diag::Scope scope("HostScene");
  app_system_ = app_system;
  pui_ = pui;
  if (!app_system_ || !pui_ || !Root_Domain)
    return false;

  layer_manager_ = mono_class_from_name(app_system_,
                                        "Sce.Vsh.ShellUI.AppSystem",
                                        "LayerManager");
  scene_class_ = mono_class_from_name(pui_, "Sce.PlayStation.PUI.UI2", "Scene");
  find_scene_ =
      layer_manager_ ? mono_class_get_method_from_name(
                           layer_manager_, "FindContainerSceneByPath", 1)
                     : nullptr;
  X5Guard::Diag::Note(X5Guard::Diag::Kind::Class,
                      "Sce.Vsh.ShellUI.AppSystem.LayerManager",
                      layer_manager_ != nullptr);
  X5Guard::Diag::Note(X5Guard::Diag::Kind::Class, "Sce.PlayStation.PUI.UI2.Scene",
                      scene_class_ != nullptr);
  if (layer_manager_)
    X5Guard::Diag::Note(X5Guard::Diag::Kind::Method,
                        "LayerManager.FindContainerSceneByPath/1",
                        find_scene_ != nullptr);
  return layer_manager_ && scene_class_ && find_scene_;
}

MonoObject *HostScene::FindScene(const char *path, MonoObject **exception) {
  if (!path || !find_scene_ || !mono_runtime_invoke || !mono_string_new)
    return nullptr;
  MonoDomain *domain = calling_domain();
  if (!domain)
    return nullptr;
  MonoString *path_arg = mono_string_new(domain, path);
  if (!path_arg)
    return nullptr;
  void *args[1] = {path_arg};
  MonoObject *local_exception = nullptr;
  MonoObject *scene =
      mono_runtime_invoke(find_scene_, nullptr, args, &local_exception);
  if (exception)
    *exception = local_exception;
  return local_exception ? nullptr : scene;
}

MonoObject *HostScene::GetRoot(MonoObject *scene) {
  return scene && scene_class_
             ? AniketosUI::MonoPropertyCache::Get<MonoObject *>(
                   scene_class_, scene, "RootWidget")
             : nullptr;
}

bool HostScene::ResolvePath(const char *path, HostSnapshot &out, bool) {
  MonoObject *scene = FindScene(path, nullptr);
  MonoObject *root = scene ? GetRoot(scene) : nullptr;
  if (!scene || !root)
    return false;

  MonoClass *actual =
      mono_object_get_class ? mono_object_get_class(scene) : nullptr;
  out.scene = scene;
  out.root = root;
  out.path = path;
  out.scene_namespace =
      actual && mono_class_get_namespace ? mono_class_get_namespace(actual)
                                         : "unknown";
  out.scene_type =
      actual && mono_class_get_name ? mono_class_get_name(actual) : "unknown";
  return true;
}

void HostScene::ProbeCandidates() {
  if (probed_)
    return;
  probed_ = true;
  for (const Candidate &candidate : kCandidates) {
    HostSnapshot ignored{};
    (void)ResolvePath(candidate.path, ignored, true);
  }
}

bool HostScene::Resolve(HostSnapshot &out) {
  ProbeCandidates();
  for (const Candidate &candidate : kCandidates) {
    if (candidate.selectable && ResolvePath(candidate.path, out, false))
      return true;
  }
  out = {};
  return false;
}

namespace {

FocusLayer read_focus_layer() {
  ensure_focus_resolved();
  if (!s_focus_vtable || !mono_field_static_get_value)
    return FocusLayer::Unknown;
  int32_t value = -1;
  mono_field_static_get_value(s_focus_vtable, s_focus_field, &value);
  if (value == s_focus_top_menu)
    return FocusLayer::TopMenu;
  if (value == s_focus_shell_app)
    return FocusLayer::ShellApp;
  if (value == s_focus_game)
    return FocusLayer::Game;
  return FocusLayer::Other;
}

bool s_frame_sampled = false;
FocusLayer s_frame_focus = FocusLayer::Unknown;
int s_frame_home_visible = -1;

}

void BeginFrame() {
  s_frame_focus = read_focus_layer();
  s_frame_sampled = true;
  s_frame_home_visible = -1;
}

FocusLayer CurrentFocusLayer() {
  return s_frame_sampled ? s_frame_focus : read_focus_layer();
}

bool HomeInSight() {
  if (s_frame_home_visible < 0) {
    const FocusLayer focus = CurrentFocusLayer();
    if (focus == FocusLayer::TopMenu) {
      s_frame_home_visible = 1;
    } else if (focus == FocusLayer::Unknown) {
      MonoObject *root = AniketosUI::HomeScene::Root();
      float opacity = 1.0f;
      s_frame_home_visible =
          root && (!AniketosUI::Reflect::FloatProperty(
                       root, "get_FinalOpacity", &opacity) ||
                   opacity > 0.05f)
              ? 1
              : 0;
    } else {
      s_frame_home_visible = 0;
    }
  }
  return s_frame_home_visible > 0;
}

bool GameLayerFocused() {
  ensure_focus_resolved();
  if (!s_game_vtable || !mono_field_static_get_value)
    return false;
  int32_t value = -1;
  mono_field_static_get_value(s_game_vtable, s_focus_field, &value);
  return value == s_focus_game;
}

}
