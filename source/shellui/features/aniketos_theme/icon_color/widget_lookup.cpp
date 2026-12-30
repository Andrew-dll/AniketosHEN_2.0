#include "icon_color_internal.hpp"

#include "aniketos_ui/home_scene.hpp"
#include "aniketos_ui/mono_reflect.hpp"
#include "hooked_funcs.hpp"
#include "x5guard/diag.hpp"

#include <aniketos/distribution.h>

#include <iterator>
#include <unordered_map>

namespace AniketosTheme::IconColor {
namespace {

namespace HomeScene = AniketosUI::HomeScene;
namespace Reflect = AniketosUI::Reflect;

constexpr int kMaxSettingsParents = 16;

std::unordered_map<MonoClass *, MonoMethod *> s_disposed_getters;

MonoMethod *find_getter(MonoClass *klass, const char *property,
                        const char *method) {
  MonoProperty *found = find_property_in_hierarchy(klass, property);
  MonoMethod *getter = found ? mono_property_get_get_method(found) : nullptr;
  return getter ? getter : Reflect::MethodOf(klass, method, 0);
}

const void *invoke_unboxed(MonoMethod *getter, MonoObject *object) {
  if (!getter || !object)
    return nullptr;
  MonoObject *exception = nullptr;
  MonoObject *value = mono_runtime_invoke(getter, object, nullptr, &exception);
  return exception || !value ? nullptr : mono_object_unbox(value);
}

bool invoke_bool(MonoMethod *getter, MonoObject *object, bool *value) {
  const void *unboxed = invoke_unboxed(getter, object);
  if (!unboxed)
    return false;
  *value = *static_cast<const uint8_t *>(unboxed) != 0;
  return true;
}

MonoMethod *disposed_getter(MonoClass *klass) {
  const auto known = s_disposed_getters.find(klass);
  if (known != s_disposed_getters.end())
    return known->second;
  MonoMethod *getter = find_getter(klass, "IsDisposed", "get_IsDisposed");
  s_disposed_getters.emplace(klass, getter);
  return getter;
}

std::string object_text(MonoObject *object, const char *property) {
  MonoObject *value = HomeScene::PropertyObject(object, property);
  return Mono_to_String(reinterpret_cast<MonoString *>(value));
}

bool hierarchy_name_contains(MonoClass *klass, const char *needle) {
  for (; klass; klass = mono_class_get_parent(klass)) {
    const char *name = class_name(klass);
    if (name && contains(ascii_lower(name), needle))
      return true;
  }
  return false;
}

struct ClassFacts {
  MonoClass *klass;
  bool icon;
  bool settings;
};

const ClassFacts &class_facts(MonoClass *klass) {
  static ClassFacts cache[64] = {};
  static size_t next = 0;
  for (const ClassFacts &known : cache)
    if (known.klass == klass)
      return known;
  ClassFacts &entry = cache[next];
  next = (next + 1) % std::size(cache);
  entry = {klass, hierarchy_name_contains(klass, "icon"),
           hierarchy_name_contains(klass, "settings")};
  return entry;
}

std::string picture_uris(MonoObject *object) {
  X5Guard::Diag::Probe optional_probe;
  std::string uris = object_text(object, "IconUri");
  for (const char *property : {"Image", "IconImage"}) {
    if (MonoObject *asset = HomeScene::PropertyObject(object, property))
      uris += " " + object_text(asset, "Uri");
  }
  return uris;
}

bool own_colours(const std::string &uris) {
  return contains(uris, "/" ANIKETOS_DIST_DIR_NAME "/") ||
         contains(ascii_lower(uris), "emoji");
}

bool inside_settings(MonoObject *object) {
  if (class_facts(mono_object_get_class(object)).settings)
    return true;
  MonoObject *parent = object;
  for (int depth = 0; depth < kMaxSettingsParents; ++depth) {
    if (contains(ascii_lower(object_text(parent, "TestId") + " " +
                             object_text(parent, "Name")),
                 "setting"))
      return true;
    parent = HomeScene::Parent(parent);
    if (!parent)
      return false;
    if (class_facts(mono_object_get_class(parent)).settings)
      return true;
  }
  return false;
}

}

std::string ascii_lower(std::string value) {
  for (char &c : value) {
    if (c >= 'A' && c <= 'Z')
      c = static_cast<char>(c - 'A' + 'a');
  }
  return value;
}

bool contains(const std::string &value, const char *needle) {
  return value.find(needle) != std::string::npos;
}

std::string type_name(MonoType *type) {
  char *name = type ? mono_type_get_name(type) : nullptr;
  if (!name)
    return {};
  std::string result(name);
  mono_free(name);
  return result;
}

const char *class_name(MonoClass *klass) {
  return klass ? mono_class_get_name(klass) : nullptr;
}

bool derives_from(MonoClass *klass, MonoClass *ancestor) {
  if (!ancestor)
    return false;
  for (; klass; klass = mono_class_get_parent(klass)) {
    if (klass == ancestor)
      return true;
  }
  return false;
}

MonoProperty *find_property_in_hierarchy(MonoClass *klass, const char *wanted) {
  for (; klass; klass = mono_class_get_parent(klass)) {
    if (MonoProperty *property =
            mono_class_get_property_from_name(klass, wanted))
      return property;
  }
  return nullptr;
}

MonoType *setter_parameter(MonoMethod *method) {
  MonoMethodSignature *signature =
      method ? mono_method_signature(method) : nullptr;
  if (!signature)
    return nullptr;
  const std::string result =
      type_name(mono_signature_get_return_type(signature));
  if ((result != "System.Void" && result != "void") ||
      mono_signature_get_param_count(signature) != 1)
    return nullptr;
  void *iter = nullptr;
  return mono_signature_get_params(signature, &iter);
}

bool uicolor_setter(MonoMethod *method) {
  MonoType *param = setter_parameter(method);
  return param && contains(type_name(param), "UIColor");
}

bool read_color(MonoMethod *getter, MonoObject *object, UIColor *color) {
  const void *unboxed = invoke_unboxed(getter, object);
  if (!unboxed)
    return false;
  *color = *static_cast<const UIColor *>(unboxed);
  return true;
}

bool object_disposed(MonoObject *object) {
  if (!object)
    return false;
  MonoMethod *getter = disposed_getter(mono_object_get_class(object));
  if (bool (*direct)(MonoObject *) =
          reinterpret_cast<decltype(direct)>(Reflect::Compiled(getter)))
    return direct(object);
  bool disposed = false;
  return invoke_bool(getter, object, &disposed) && disposed;
}

bool is_image_box_descendant(MonoClass *klass) {
  return derives_from(klass, s_image_filter.box_class);
}

bool keeps_own_colours(MonoObject *object) {
  return own_colours(picture_uris(object));
}

bool widget_should_tint(MonoObject *object) {
  const std::string pictures = picture_uris(object);
  if (own_colours(pictures))
    return false;
  MonoClass *klass = mono_object_get_class(object);
  const char *type = class_name(klass);
  const std::string text = ascii_lower(object_text(object, "TestId") + " " +
                                       object_text(object, "Name"));
  const std::string all = ascii_lower(type ? type : "") + " " + text;
  // Settings also shows photos, avatars and QR codes: only system art counts.
  const bool settings = contains(pictures, "cxml://") && inside_settings(object);
  if (contains(all, "background") || contains(all, "tile") ||
      contains(all, "artwork"))
    return false;
  if (contains(all, "avatar") && !settings)
    return false;
  return class_facts(klass).icon || contains(text, "icon") ||
         contains(pictures, "/iconid_") || settings;
}

}
