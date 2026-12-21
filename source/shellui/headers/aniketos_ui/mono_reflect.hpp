#pragma once

#include "external_symbols.hpp"

#include <cstdint>
#include <initializer_list>

namespace AniketosUI::Reflect {

inline MonoObject *Target(uint32_t handle) {
  return handle && mono_gchandle_get_target ? mono_gchandle_get_target(handle)
                                            : nullptr;
}

inline void Release(uint32_t &handle) {
  if (handle && mono_gchandle_free)
    mono_gchandle_free(handle);
  handle = 0;
}

inline void Hold(uint32_t &handle, MonoObject *object, bool strong = false) {
  Release(handle);
  if (!object)
    return;
  if (strong) {
    if (mono_gchandle_new)
      handle = mono_gchandle_new(object, 0);
  } else if (mono_gchandle_new_weakref) {
    handle = mono_gchandle_new_weakref(object, 0);
  }
}

inline MonoMethod *DeclaredMethod(MonoClass *klass, const char *name,
                                  int parameters) {
  return klass ? mono_class_get_method_from_name(klass, name, parameters)
               : nullptr;
}

bool HasSignature(MonoMethod *method, std::initializer_list<const char *> params,
                  const char *returns = nullptr);
MonoMethod *MethodOf(MonoClass *klass, const char *name, int parameters);
MonoMethod *MethodOf(MonoObject *object, const char *name, int parameters);
MonoClassField *FindField(MonoObject *object, const char *name);
MonoObject *FieldValue(MonoObject *object, const char *name);
MonoClass *NestedClass(MonoClass *outer, const char *name);
bool EnumValue(MonoClass *type, const char *member, int32_t *value);
MonoImage *LoadedImage(const char *name);
bool Call(MonoObject *object, const char *name, int parameters,
          void **arguments = nullptr, MonoObject **result = nullptr);
bool FloatProperty(MonoObject *object, const char *getter, float *out);
float FloatProperty(MonoObject *object, const char *getter);

void *Compiled(MonoMethod *method);
void *Thunk(MonoClass *klass, const char *name, int parameters);
void *Thunk(MonoObject *object, const char *name, int parameters);

template <typename Result>
bool Read(MonoObject *object, const char *getter, Result *out) {
  if (!out)
    return false;
  auto method =
      reinterpret_cast<Result (*)(MonoObject *)>(Thunk(object, getter, 0));
  if (!method)
    return false;
  *out = method(object);
  return true;
}

template <typename Param>
bool Write(MonoObject *object, const char *setter, Param value) {
  auto method =
      reinterpret_cast<void (*)(MonoObject *, Param)>(Thunk(object, setter, 1));
  if (!method)
    return false;
  method(object, value);
  return true;
}

}
