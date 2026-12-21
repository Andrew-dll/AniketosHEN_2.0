#include "x5guard/diag.hpp"
#include "aniketos_ui/home_scene.hpp"

#include "aniketos_theme/clock/shell_clock.hpp"
#include "aniketos_ui/mono_reflect.hpp"
#include "aniketos_ui/monotonic_clock.hpp"
#include "external_symbols.hpp"
#include "hooked_funcs.hpp"

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <mutex>

namespace AniketosUI::HomeScene {
namespace {

std::atomic<MonoMethod *> s_is_disposed_getter{nullptr};
uint32_t s_own_root = 0;
std::mutex s_own_root_mutex;

MonoObject *scene_field(MonoObject *object, const char *name) {
  MonoClassField *field = Reflect::FindField(object, name);
  MonoObject *value = nullptr;
  if (field)
    mono_field_get_value(object, field, &value);
  return value;
}

MonoObject *scene_call(MonoObject *object, const char *name, int parameters,
                       void **arguments) {
  MonoObject *value = nullptr;
  return Reflect::Call(object, name, parameters, arguments, &value) ? value
                                                                    : nullptr;
}

int32_t list_count(MonoObject *list) {
  MonoObject *boxed = scene_call(list, "get_Count", 0, nullptr);
  return boxed ? *static_cast<int32_t *>(mono_object_unbox(boxed)) : 0;
}

template <typename Wanted>
MonoObject *find_sub_scene(MonoObject *scene, int depth, Wanted wanted) {
  if (!scene || depth > 8)
    return nullptr;
  X5Guard::Diag::Probe optional_probe;
  if (wanted(scene))
    return scene;
  MonoObject *list = scene_field(scene, "subSceneList");
  const int32_t count = list_count(list);
  for (int32_t index = 0; index < count && index < 40; ++index) {
    void *arguments[1] = {&index};
    if (MonoObject *found = find_sub_scene(
            scene_call(list, "get_Item", 1, arguments), depth + 1, wanted))
      return found;
  }
  return nullptr;
}

void visit_scene(MonoObject *scene, int depth,
                 void (*visit)(MonoObject *root, void *context),
                 void *context) {
  if (!scene || depth > 10)
    return;
  X5Guard::Diag::Probe optional_probe;
  if (MonoObject *root = scene_field(scene, "rootWidget")) {
    if (!IsDisposed(root))
      visit(root, context);
  }
  for (const char *list_name : {"subSceneList", "modalSceneList"}) {
    MonoObject *list = scene_field(scene, list_name);
    const int32_t count = list_count(list);
    for (int32_t index = 0; index < count && index < 40; ++index) {
      void *arguments[1] = {&index};
      visit_scene(scene_call(list, "get_Item", 1, arguments), depth + 1, visit,
                  context);
    }
  }
}

MonoMethod *property_getter(MonoObject *object, const char *name) {
  char method[64];
  std::snprintf(method, sizeof(method), "get_%s", name);
  return Reflect::MethodOf(object, method, 0);
}

}

void ResolveDisposedGetter(MonoClass *widget_class) {
  if (!widget_class || s_is_disposed_getter.load(std::memory_order_acquire))
    return;
  for (MonoClass *klass = widget_class; klass;
       klass = mono_class_get_parent ? mono_class_get_parent(klass) : nullptr) {
    MonoProperty *disposed =
        mono_class_get_property_from_name
            ? mono_class_get_property_from_name(klass, "IsDisposed")
            : nullptr;
    MonoMethod *getter =
        disposed && mono_property_get_get_method
            ? mono_property_get_get_method(disposed)
            : nullptr;
    if (!getter)
      continue;
    MonoMethod *expected = nullptr;
    (void)s_is_disposed_getter.compare_exchange_strong(
        expected, getter, std::memory_order_release,
        std::memory_order_relaxed);
    return;
  }
}

bool IsDisposed(MonoObject *widget) {
  MonoMethod *method = s_is_disposed_getter.load(std::memory_order_acquire);
  if (!widget || !method)
    return false;
  using Getter = bool (*)(MonoObject *);
  static std::atomic<Getter> getter{nullptr};
  Getter compiled = getter.load(std::memory_order_acquire);
  if (!compiled && mono_compile_method) {
    compiled = reinterpret_cast<Getter>(mono_compile_method(method));
    if (compiled)
      getter.store(compiled, std::memory_order_release);
  }
  return compiled ? compiled(widget) : false;
}

namespace {

struct ParentGetters {
  MonoClass *klass = nullptr;
  MonoMethod *getters[8] = {};
  int count = 0;
};
ParentGetters s_parent_getters[64];
std::mutex s_parent_getters_mutex;

int parent_getters(MonoClass *widget_class, MonoMethod *(&out)[8]) {
  const size_t start = (reinterpret_cast<uintptr_t>(widget_class) >> 4) % 64;
  std::lock_guard<std::mutex> lock(s_parent_getters_mutex);
  size_t slot = start;
  for (size_t probe = 0; probe < 64; ++probe) {
    const size_t candidate = (start + probe) % 64;
    if (s_parent_getters[candidate].klass == widget_class ||
        !s_parent_getters[candidate].klass) {
      slot = candidate;
      break;
    }
  }
  ParentGetters &entry = s_parent_getters[slot];
  if (entry.klass != widget_class) {
    entry = ParentGetters{};
    entry.klass = widget_class;
    for (MonoClass *klass = widget_class; klass;
         klass = mono_class_get_parent(klass)) {
      for (const char *getter_name : {"get_Parent", "get_NativeParent"}) {
        MonoMethod *getter =
            mono_class_get_method_from_name(klass, getter_name, 0);
        if (getter && entry.count < 8)
          entry.getters[entry.count++] = getter;
      }
    }
  }
  std::copy(entry.getters, entry.getters + entry.count, out);
  return entry.count;
}

}

MonoObject *Parent(MonoObject *widget) {
  if (!widget || !mono_object_get_class || !mono_class_get_method_from_name ||
      !mono_runtime_invoke || !mono_class_get_parent)
    return nullptr;
  MonoClass *klass = mono_object_get_class(widget);
  if (!klass)
    return nullptr;
  MonoMethod *getters[8];
  const int count = parent_getters(klass, getters);
  for (int index = 0; index < count; ++index) {
    MonoObject *(*getter)(MonoObject *) = reinterpret_cast<decltype(getter)>(
        Reflect::Compiled(getters[index]));
    MonoObject *exception = nullptr;
    MonoObject *parent =
        getter ? getter(widget)
               : mono_runtime_invoke(getters[index], widget, nullptr,
                                     &exception);
    if (!exception && parent)
      return parent;
  }
  return nullptr;
}

MonoObject *TopWidget(MonoObject *widget) {
  for (int depth = 0; depth < 24; ++depth) {
    MonoObject *parent = Parent(widget);
    if (!parent || parent == widget)
      break;
    widget = parent;
  }
  return widget;
}

MonoObject *OwnRoot() {
  std::lock_guard<std::mutex> lock(s_own_root_mutex);
  MonoObject *cached = Reflect::Target(s_own_root);
  if (cached && !IsDisposed(cached))
    return cached;
  Reflect::Release(s_own_root);
  static uint64_t next_try_ms = 0;
  const uint64_t now_ms = MonotonicMs();
  if (now_ms < next_try_ms)
    return nullptr;
  next_try_ms = now_ms + 250;
  MonoObject *scene =
      scene_call(ShellClock::ClockSceneRoot(), "get_ParentScene", 0, nullptr);
  for (int guard = 0; scene && guard < 16; ++guard) {
    MonoObject *up = scene_field(scene, "superScene");
    if (!up)
      break;
    scene = up;
  }
  MonoObject *layer = find_sub_scene(scene, 0, [](MonoObject *candidate) {
    MonoObject *exception = nullptr;
    MonoString *text = mono_object_to_string(candidate, &exception);
    return text && !exception &&
           Mono_to_String(text).rfind("TopMenu ", 0) == 0;
  });
  MonoObject *render = find_sub_scene(layer, 0, [](MonoObject *candidate) {
    return !std::strcmp(mono_class_get_name(mono_object_get_class(candidate)),
                        "AppScene") &&
           scene_field(candidate, "rootWidget");
  });
  MonoObject *root = scene_field(render, "rootWidget");
  if (!root || IsDisposed(root) || !mono_gchandle_new_weakref)
    return nullptr;
  s_own_root = mono_gchandle_new_weakref(root, 0);
  return root;
}

bool Contains(MonoObject *widget) {
  MonoObject *home = OwnRoot();
  return home && widget && TopWidget(widget) == home;
}

MonoObject *Root() {
  MonoObject *clock_root = ShellClock::ClockSceneRoot();
  MonoObject *home = OwnRoot();
  return home ? home : clock_root;
}

void VisitSceneRoots(void (*visit)(MonoObject *root, void *context),
                     void *context) {
  MonoObject *scene = scene_call(Root(), "get_ParentScene", 0, nullptr);
  for (int guard = 0; scene && guard < 16; ++guard) {
    MonoObject *up = scene_field(scene, "superScene");
    if (!up)
      break;
    scene = up;
  }
  visit_scene(scene, 0, visit, context);
}

MonoObject *PropertyObject(MonoObject *object, const char *name) {
  MonoMethod *getter = property_getter(object, name);
  if (!getter)
    return nullptr;
  MonoObject *exception = nullptr;
  MonoObject *value = mono_runtime_invoke(getter, object, nullptr, &exception);
  return exception ? nullptr : value;
}

std::string PropertyText(MonoObject *object, const char *name) {
  MonoMethod *getter = property_getter(object, name);
  if (!getter)
    return "-";
  MonoObject *exception = nullptr;
  MonoObject *value = mono_runtime_invoke(getter, object, nullptr, &exception);
  if (exception || !value)
    return exception ? "!" : "null";
  MonoObject *string_exception = nullptr;
  MonoString *text = mono_object_to_string(value, &string_exception);
  std::string out = string_exception || !text ? "?" : Mono_to_String(text);
  if (out.size() > 60)
    out.resize(60);
  return out;
}

void RemoveStaleChildren(MonoObject *root) {
  MonoObject *parents[2] = {root, PropertyObject(root, "FirstChild")};
  for (MonoObject *parent : parents) {
    MonoObject *child = PropertyObject(parent, "FirstChild");
    for (int guard = 0; child && guard < 64; ++guard) {
      MonoObject *next = PropertyObject(child, "NextSibling");
      if (PropertyText(child, "Name").rfind("id_anivsh_", 0) == 0)
        Reflect::Call(child, "RemoveFromParent", 0);
      child = next;
    }
  }
}

}
