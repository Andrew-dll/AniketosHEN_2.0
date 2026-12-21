#pragma once

#include "external_symbols.hpp"

#include <type_traits>

namespace AniketosUI::MonoPropertyCache {

enum class Kind : int { GetThunk, SetThunk, SetMethod };

void *Accessor(MonoClass *klass, const char *property, Kind kind);
MonoMethod *Method(MonoClass *klass, const char *name, int parameters);
void *CompiledMethod(MonoMethod *method);

template <typename Result>
Result Get(MonoClass *klass, MonoObject *instance, const char *property) {
  void *thunk = Accessor(klass, property, Kind::GetThunk);
  if (!thunk)
    return Result{};
  if (instance) {
    auto method = reinterpret_cast<Result (*)(MonoObject *)>(thunk);
    return method(instance);
  }
  auto method = reinterpret_cast<Result (*)()>(thunk);
  return method();
}

template <typename Param>
void Set(MonoClass *klass, MonoObject *instance, const char *property,
         Param value) {
  if (!instance)
    return;
  void *thunk = Accessor(klass, property, Kind::SetThunk);
  if (!thunk)
    return;
  auto method = reinterpret_cast<void (*)(MonoObject *, Param)>(thunk);
  method(instance, value);
}

template <typename Param>
void SetInvoke(MonoClass *klass, MonoObject *instance, const char *property,
               Param value) {
  if (!instance || !mono_runtime_invoke)
    return;
  auto setter =
      static_cast<MonoMethod *>(Accessor(klass, property, Kind::SetMethod));
  if (!setter)
    return;
  void *argument = nullptr;
  if constexpr (std::is_pointer_v<Param>)
    argument = const_cast<void *>(static_cast<const void *>(value));
  else
    argument = &value;
  void *arguments[] = {argument};
  mono_runtime_invoke(setter, instance, arguments, nullptr);
}

MonoObject *ScratchColor(float r, float g, float b, float a);

}
