#include "aniketos_shell/home/control_center_entry.hpp"

#include "aniketos_shell/core/embedded_assets.hpp"
#include "aniketos_shell/home/hen_menu.hpp"
#include "aniketos_ui/home_scene.hpp"
#include "aniketos_ui/mono_property_cache.hpp"
#include "aniketos_ui/mono_reflect.hpp"
#include "hooked_funcs.hpp"
#include "x5guard/diag.hpp"

#include <aniketos/detour.h>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <string>

namespace HomeScene = AniketosUI::HomeScene;
namespace Reflect = AniketosUI::Reflect;

namespace ControlCenterEntry {
namespace {

constexpr const char *kButtonTestId = "fc-button-gaming-lounge-icon-button";
constexpr const char *kLabelHolderTestId =
    "fc-button-gaming-lounge-label-layout";
constexpr const char *kLabel = "Aniketos";
constexpr int kMaxSceneDepth = 14;
constexpr int kMaxSubScenes = 40;
constexpr int kMaxSceneClimb = 16;
constexpr int kMaxWidgetDepth = 40;
constexpr int kMaxWidgetSiblings = 64;
constexpr int kMaxWidgetBudget = 600;
constexpr int kMaxFocusDepth = 4;
constexpr int kSceneSearchIntervalFrames = 60;
constexpr int kSceneRefreshSearchCount = 10;
constexpr uint64_t kHiddenIconInterval = 15;

using DispatchEvent = void (*)(MonoObject *, MonoObject *);
DispatchEvent s_original_dispatch = nullptr;

std::atomic<bool> s_button_focused{false};
std::atomic<bool> s_pressed{false};

uint32_t s_icon_handle = 0;
std::string s_icon_source;
uint32_t s_icon_shown_handle = 0;
uint32_t s_inverted_icon_shown_handle = 0;
std::atomic<bool> s_visible{false};

uint32_t s_button_handle = 0;
uint32_t s_label_holder_handle = 0;
uint32_t s_scene_handle = 0;
int s_scene_searches = 0;
int s_search_countdown = 0;
uint64_t s_hidden_frames = 0;

MonoDomain *current_domain() {
  MonoDomain *domain = mono_domain_get ? mono_domain_get() : nullptr;
  return domain ? domain : Root_Domain;
}

const char *class_name(MonoObject *object) {
  if (!object || !mono_object_get_class || !mono_class_get_name)
    return nullptr;
  MonoClass *klass = mono_object_get_class(object);
  return klass ? mono_class_get_name(klass) : nullptr;
}

MonoObject *get_property(MonoObject *object, const char *getter) {
  MonoObject *value = nullptr;
  return Reflect::Call(object, getter, 0, nullptr, &value) ? value : nullptr;
}

bool get_bool_property(MonoObject *object, const char *getter) {
  MonoObject *boxed = get_property(object, getter);
  if (!boxed || !mono_object_unbox)
    return false;
  const void *value = mono_object_unbox(boxed);
  return value && *static_cast<const bool *>(value);
}

std::string get_string_property(MonoObject *object, const char *getter) {
  return Mono_to_String(
      reinterpret_cast<MonoString *>(get_property(object, getter)));
}

std::string to_string(MonoObject *object) {
  if (!object || !mono_object_to_string)
    return {};
  MonoObject *exception = nullptr;
  MonoString *managed = mono_object_to_string(object, &exception);
  return exception ? std::string() : Mono_to_String(managed);
}

int list_count(MonoObject *list) {
  MonoObject *boxed = get_property(list, "get_Count");
  if (!boxed || !mono_object_unbox)
    return 0;
  const void *value = mono_object_unbox(boxed);
  return value ? *static_cast<const int32_t *>(value) : 0;
}

MonoObject *list_item(MonoObject *list, int32_t index) {
  void *args[1] = {&index};
  MonoObject *item = nullptr;
  return Reflect::Call(list, "get_Item", 1, args, &item) ? item : nullptr;
}

template <typename Predicate>
MonoObject *find_scene(MonoObject *scene, int depth,
                       const Predicate &predicate) {
  if (!scene || depth > kMaxSceneDepth)
    return nullptr;
  if (predicate(scene))
    return scene;
  MonoObject *list = nullptr;
  {
    X5Guard::Diag::Probe optional_probe;
    list = Reflect::FieldValue(scene, "subSceneList");
  }
  const int count = list ? list_count(list) : 0;
  for (int i = 0; i < count && i < kMaxSubScenes; ++i) {
    if (MonoObject *found =
            find_scene(list_item(list, i), depth + 1, predicate))
      return found;
  }
  return nullptr;
}

MonoObject *control_center_scene() {
  MonoObject *scene = get_property(HomeScene::Root(), "get_ParentScene");
  for (int guard = 0; scene && guard < kMaxSceneClimb; ++guard) {
    MonoObject *up = Reflect::FieldValue(scene, "superScene");
    if (!up)
      break;
    scene = up;
  }
  MonoObject *layer = find_scene(scene, 0, [](MonoObject *candidate) {
    return to_string(candidate).rfind("PControlCenter", 0) == 0;
  });
  return find_scene(layer, 0, [](MonoObject *candidate) {
    const char *name = class_name(candidate);
    return name && !std::strcmp(name, "AppScene");
  });
}

void find_widgets(MonoObject *widget, int depth, int &budget) {
  if (!widget || depth > kMaxWidgetDepth || budget-- <= 0)
    return;
  const std::string test_id = get_string_property(widget, "get_TestId");
  if (test_id == kButtonTestId)
    Reflect::Hold(s_button_handle, widget);
  else if (test_id == kLabelHolderTestId)
    Reflect::Hold(s_label_holder_handle, widget);
  MonoObject *child = get_property(widget, "get_FirstChild");
  for (int guard = 0; child && guard < kMaxWidgetSiblings; ++guard) {
    find_widgets(child, depth + 1, budget);
    child = get_property(child, "get_NextSibling");
  }
}

void dispatch_press_hook(MonoObject *event, MonoObject *emitter) {
  if (s_button_focused.load(std::memory_order_relaxed) &&
      HenMenu::Available()) {
    s_pressed.store(true, std::memory_order_relaxed);
    return;
  }
  if (s_original_dispatch)
    s_original_dispatch(event, emitter);
}

MonoMethod *find_string_constructor(MonoClass *klass) {
  if (!klass || !mono_class_get_methods || !mono_method_get_name ||
      !mono_method_signature || !mono_signature_get_param_count ||
      !mono_signature_get_params || !mono_type_get_name)
    return nullptr;
  void *iter = nullptr;
  while (MonoMethod *method = mono_class_get_methods(klass, &iter)) {
    const char *name = mono_method_get_name(method);
    if (!name || std::strcmp(name, ".ctor") != 0)
      continue;
    MonoMethodSignature *signature = mono_method_signature(method);
    if (!signature || mono_signature_get_param_count(signature) != 1)
      continue;
    void *param_iter = nullptr;
    MonoType *param = mono_signature_get_params(signature, &param_iter);
    char *type = param ? mono_type_get_name(param) : nullptr;
    const bool takes_string = type && !std::strcmp(type, "System.String");
    if (type && mono_free)
      mono_free(type);
    if (takes_string)
      return method;
  }
  return nullptr;
}

MonoObject *get_icon_asset() {
  const char *path = AniketosIconPath();
  if (!path)
    return nullptr;
  if (s_icon_source != path) {
    Reflect::Release(s_icon_handle);
    Reflect::Release(s_icon_shown_handle);
    Reflect::Release(s_inverted_icon_shown_handle);
  }
  s_icon_source = path;
  if (MonoObject *asset = Reflect::Target(s_icon_handle))
    return asset;
  MonoDomain *domain = current_domain();
  MonoImage *pui = getDLLimage("Sce.PlayStation.PUI.dll");
  MonoClass *klass =
      pui && *path && mono_class_from_name
          ? mono_class_from_name(pui, "Sce.PlayStation.PUI", "ImageAsset")
          : nullptr;
  MonoMethod *constructor = klass ? find_string_constructor(klass) : nullptr;
  if (!constructor || !domain || !mono_object_new || !mono_string_new ||
      !mono_runtime_invoke)
    return nullptr;
  MonoObject *asset = mono_object_new(domain, klass);
  if (!asset)
    return nullptr;
  MonoString *managed_path = mono_string_new(domain, path);
  if (!managed_path)
    return nullptr;
  void *args[1] = {managed_path};
  MonoObject *exception = nullptr;
  mono_runtime_invoke(constructor, asset, args, &exception);
  if (exception)
    return nullptr;
  Reflect::Hold(s_icon_handle, asset, true);
  return asset;
}

void set_property(MonoObject *object, const char *setter, MonoObject *value) {
  void *args[1] = {value};
  Reflect::Call(object, setter, 1, args);
}

void apply_icon(MonoObject *button, const char *getter, const char *setter,
                MonoObject *asset, uint32_t &shown) {
  MonoObject *current = get_property(button, getter);
  if (current == asset || (current && current == Reflect::Target(shown)))
    return;
  set_property(button, setter, asset);
  Reflect::Hold(shown, get_property(button, getter));
}

MonoObject *get_button() {
  MonoObject *button = Reflect::Target(s_button_handle);
  if (button && HomeScene::IsDisposed(button)) {
    Reflect::Hold(s_button_handle, nullptr);
    Reflect::Hold(s_label_holder_handle, nullptr);
    button = nullptr;
  }
  return button;
}

MonoObject *search_button() {
  if (--s_search_countdown > 0)
    return nullptr;
  s_search_countdown = kSceneSearchIntervalFrames;
  MonoObject *scene = Reflect::Target(s_scene_handle);
  MonoObject *root = Reflect::FieldValue(scene, "rootWidget");
  if (!root || HomeScene::IsDisposed(root) ||
      ++s_scene_searches >= kSceneRefreshSearchCount) {
    scene = control_center_scene();
    Reflect::Hold(s_scene_handle, scene);
    root = Reflect::FieldValue(scene, "rootWidget");
    s_scene_searches = 0;
  }
  int budget = kMaxWidgetBudget;
  find_widgets(root, 0, budget);
  return Reflect::Target(s_button_handle);
}

bool has_button_focus(MonoObject *button) {
  MonoObject *node = button;
  for (int depth = 0; node && depth < kMaxFocusDepth; ++depth) {
    if (get_bool_property(node, "get_Focused"))
      return true;
    node = HomeScene::Parent(node);
  }
  return false;
}

void update_label() {
  MonoObject *holder = Reflect::Target(s_label_holder_handle);
  if (!holder || HomeScene::IsDisposed(holder))
    return;
  MonoObject *node = get_property(holder, "get_FirstChild");
  for (int depth = 0; node && depth < kMaxFocusDepth; ++depth) {
    const char *name = class_name(node);
    if (name && !std::strcmp(name, "Label")) {
      if (get_string_property(node, "get_Text") != kLabel) {
        MonoDomain *domain = current_domain();
        MonoString *label =
            domain && mono_string_new ? mono_string_new(domain, kLabel)
                                      : nullptr;
        if (label) {
          void *args[1] = {label};
          Reflect::Call(node, "set_Text", 1, args);
        }
      }
      break;
    }
    node = get_property(node, "get_FirstChild");
  }
}

}

void Install(MonoImage *react_pui) {
  X5Guard::Diag::Scope scope("ControlCenterEntry");
  if (s_original_dispatch)
    return;
  if (!react_pui) {
    X5Guard::Diag::FeatureOff("ControlCenterEntry", "ReactPUI image missing");
    return;
  }
  MonoClass *press_event =
      mono_class_from_name
          ? mono_class_from_name(react_pui, "ReactNative.Views.View",
                                 "PressEvent")
          : nullptr;
  X5Guard::Diag::Note(X5Guard::Diag::Kind::Class,
                      "ReactNative.Views.View.PressEvent",
                      press_event != nullptr);
  const uint64_t address =
      press_event
          ? Get_Address_of_Method(react_pui, press_event, "Dispatch", 1)
          : 0;
  const bool installed =
      address &&
      InstallDetour(address, reinterpret_cast<void *>(&dispatch_press_hook),
                    reinterpret_cast<void **>(&s_original_dispatch));
  if (!installed) {
    s_original_dispatch = nullptr;
    X5Guard::Diag::FeatureOff(
        "ControlCenterEntry",
        address ? "PressEvent.Dispatch/1 not hooked"
                : "PressEvent.Dispatch/1 not found");
  }
}

void Tick() {
  if (!s_original_dispatch)
    return;
  if (s_pressed.exchange(false, std::memory_order_relaxed))
    HenMenu::Request(Reflect::Target(s_scene_handle));
  MonoObject *button = get_button();
  bool found_now = false;
  if (!button) {
    s_button_focused.store(false, std::memory_order_relaxed);
    s_visible.store(false, std::memory_order_relaxed);
    button = search_button();
    if (!button)
      return;
    found_now = true;
  }
  MonoClass *button_class =
      mono_object_get_class ? mono_object_get_class(button) : nullptr;
  const bool shown = AniketosUI::MonoPropertyCache::Get<bool>(
      button_class, button, "IsFinallyShown");
  const float opacity = shown ? AniketosUI::MonoPropertyCache::Get<float>(
                                    button_class, button, "FinalOpacity")
                              : 0.0f;
  s_button_focused.store(opacity > 0.5f && has_button_focus(button),
                         std::memory_order_relaxed);
  s_visible.store(opacity > 0.05f, std::memory_order_relaxed);
  if (opacity <= 0.0f && !found_now &&
      ++s_hidden_frames % kHiddenIconInterval != 0)
    return;
  if (MonoObject *asset = get_icon_asset()) {
    apply_icon(button, "get_IconImage", "set_IconImage", asset,
               s_icon_shown_handle);
    apply_icon(button, "get_InvertedIconImage", "set_InvertedIconImage",
               asset, s_inverted_icon_shown_handle);
  }
  update_label();
}

bool Visible() { return s_visible.load(std::memory_order_relaxed); }

}
