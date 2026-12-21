#include "aniketos_ui/mono_reflect.hpp"

#include "aniketos_ui/diag_lookup.hpp"
#include "aniketos_ui/mono_property_cache.hpp"

#include <cstring>
#include <string>

namespace AniketosUI::Reflect {

namespace Diag = X5Guard::Diag;
namespace Lookup = AniketosUI::DiagLookup;

namespace {

bool type_is(MonoType *type, const char *expected) {
  if (!type || !expected)
    return false;
  char *name = mono_type_get_name(type);
  if (!name)
    return false;
  const bool same = std::strcmp(name, expected) == 0;
  if (mono_free)
    mono_free(name);
  return same;
}

}

bool HasSignature(MonoMethod *method,
                  std::initializer_list<const char *> params,
                  const char *returns) {
  if (!method || !mono_method_signature || !mono_signature_get_param_count ||
      !mono_signature_get_params || !mono_type_get_name)
    return false;
  MonoMethodSignature *signature = mono_method_signature(method);
  if (!signature || mono_signature_get_param_count(signature) != params.size())
    return false;
  if (returns && (!mono_signature_get_return_type ||
                  !type_is(mono_signature_get_return_type(signature), returns)))
    return false;
  void *iter = nullptr;
  for (const char *expected : params) {
    if (!type_is(mono_signature_get_params(signature, &iter), expected))
      return false;
  }
  return true;
}

MonoMethod *MethodOf(MonoClass *klass, const char *name, int parameters) {
  return MonoPropertyCache::Method(klass, name, parameters);
}

MonoMethod *MethodOf(MonoObject *object, const char *name, int parameters) {
  if (!object || !mono_object_get_class)
    return nullptr;
  return MethodOf(mono_object_get_class(object), name, parameters);
}

MonoClassField *FindField(MonoObject *object, const char *name) {
  if (!object || !name || !mono_object_get_class ||
      !mono_class_get_field_from_name)
    return nullptr;
  MonoClass *own = mono_object_get_class(object);
  for (MonoClass *klass = own; klass;
       klass = mono_class_get_parent ? mono_class_get_parent(klass)
                                     : nullptr) {
    if (MonoClassField *field = mono_class_get_field_from_name(klass, name))
      return field;
  }
  if (Lookup::First(own, name, -1, Lookup::kMiss))
    Diag::Note(Diag::Kind::Field,
               Lookup::What(Lookup::ClassName(own), name, -1).c_str(), false,
               "no field of that name on the class or a parent");
  return nullptr;
}

MonoObject *FieldValue(MonoObject *object, const char *name) {
  static MonoObject *(*value_object)(MonoDomain *, MonoClassField *,
                                     MonoObject *) = nullptr;
  if (!value_object)
    value_object = reinterpret_cast<decltype(value_object)>(
        libmono_symbol("mono_field_get_value_object"));
  if (!value_object) {
    if (Lookup::First(nullptr, "mono_field_get_value_object", 0, Lookup::kMiss))
      Diag::Note(Diag::Kind::Symbol, "libmono:mono_field_get_value_object",
                 false, "not exported");
    return nullptr;
  }
  MonoClassField *field = FindField(object, name);
  return field ? value_object(mono_domain_get(), field, object) : nullptr;
}

MonoClass *NestedClass(MonoClass *outer, const char *name) {
  if (!outer || !name)
    return nullptr;
  static MonoClass *(*nested_types)(MonoClass *, void **) = nullptr;
  if (!nested_types)
    nested_types = reinterpret_cast<decltype(nested_types)>(
        libmono_symbol("mono_class_get_nested_types"));
  void *iter = nullptr;
  if (nested_types) {
    while (MonoClass *inner = nested_types(outer, &iter)) {
      const char *inner_name =
          mono_class_get_name ? mono_class_get_name(inner) : nullptr;
      if (inner_name && std::strcmp(inner_name, name) == 0)
        return inner;
    }
  }
  if (Lookup::First(outer, name, -1, Lookup::kMiss))
    Diag::Note(Diag::Kind::Class,
               (Lookup::ClassName(outer) + "+" + name).c_str(), false,
               nested_types ? "no nested class of that name"
                            : "mono_class_get_nested_types not exported");
  return nullptr;
}

bool EnumValue(MonoClass *type, const char *member, int32_t *value) {
  if (!type || !member || !value || !mono_field_static_get_value ||
      !mono_class_get_field_from_name || !mono_class_vtable ||
      !mono_domain_get)
    return false;
  MonoClassField *field = mono_class_get_field_from_name(type, member);
  if (!field) {
    if (Lookup::First(type, member, -1, Lookup::kMiss))
      Diag::Note(Diag::Kind::Enum,
                 Lookup::What(Lookup::ClassName(type), member, -1).c_str(),
                 false, "no member of that name");
    return false;
  }
  MonoDomain *domain = mono_domain_get();
  MonoVTable *vtable = domain ? mono_class_vtable(domain, type) : nullptr;
  if (!vtable)
    return false;
  mono_field_static_get_value(vtable, field, value);
  return true;
}

MonoImage *LoadedImage(const char *name) {
  if (!name)
    return nullptr;
  static MonoImage *(*image_loaded)(const char *) = nullptr;
  if (!image_loaded)
    image_loaded = reinterpret_cast<decltype(image_loaded)>(
        libmono_symbol("mono_image_loaded"));
  MonoImage *image = image_loaded ? image_loaded(name) : nullptr;
  if (image && Lookup::First(nullptr, name, 0, Lookup::kHit))
    Diag::Note(Diag::Kind::Image, name, true);
  return image;
}

bool Call(MonoObject *object, const char *name, int parameters,
          void **arguments, MonoObject **result) {
  MonoMethod *method = MethodOf(object, name, parameters);
  if (!method || !mono_runtime_invoke)
    return false;
  MonoObject *exception = nullptr;
  MonoObject *value =
      mono_runtime_invoke(method, object, arguments, &exception);
  if (result)
    *result = value;
  return !exception;
}

bool FloatProperty(MonoObject *object, const char *getter, float *out) {
  if (!out)
    return false;
  if (object && Read(object, getter, out))
    return true;
  MonoObject *value = nullptr;
  if (!Call(object, getter, 0, nullptr, &value) || !value ||
      !mono_object_unbox)
    return false;
  void *unboxed = mono_object_unbox(value);
  if (!unboxed)
    return false;
  *out = *static_cast<float *>(unboxed);
  return true;
}

void *Compiled(MonoMethod *method) {
  return method ? MonoPropertyCache::CompiledMethod(method) : nullptr;
}

void *Thunk(MonoClass *klass, const char *name, int parameters) {
  return Compiled(MethodOf(klass, name, parameters));
}

void *Thunk(MonoObject *object, const char *name, int parameters) {
  if (!object || !mono_object_get_class)
    return nullptr;
  return Thunk(mono_object_get_class(object), name, parameters);
}

float FloatProperty(MonoObject *object, const char *getter) {
  float value = 0.0f;
  FloatProperty(object, getter, &value);
  return value;
}

}
