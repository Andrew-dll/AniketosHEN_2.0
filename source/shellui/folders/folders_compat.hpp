/*
Copyright (C) 2026 ItsJokerZz

This program is free software; you can redistribute it and/or modify it
under the terms of the GNU General Public License as published by the
Free Software Foundation; either version 3, or (at your option) any
later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program; see the file COPYING. If not, see
<http://www.gnu.org/licenses/>.
*/

#pragma once

#include "hooked_funcs.hpp"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <type_traits>

class MonoRoot {
  uint32_t handle_;

public:
  explicit MonoRoot(MonoObject *value)
      : handle_(value ? mono_gchandle_new(value, 1) : 0) {}

  ~MonoRoot() {
    if (handle_)
      mono_gchandle_free(handle_);
  }

  MonoRoot(const MonoRoot &) = delete;
  MonoRoot &operator=(const MonoRoot &) = delete;

  MonoObject *get() const {
    return handle_ && mono_gchandle_get_target
               ? mono_gchandle_get_target(handle_)
               : nullptr;
  }
};

template <typename T>
T MonoResult(MonoObject *value) {
  if constexpr (std::is_void_v<T>) {
    return;
  } else if constexpr (std::is_pointer_v<T>) {
    return reinterpret_cast<T>(value);
  } else if constexpr (std::is_integral_v<T> || std::is_enum_v<T>) {
    static auto is_valuetype = reinterpret_cast<bool (*)(MonoClass *)>(
        libmono_symbol("mono_class_is_valuetype"));
    static auto value_size = reinterpret_cast<int (*)(MonoClass *, int *)>(
        libmono_symbol("mono_class_value_size"));
    T result{};

    if (value && mono_object_unbox && is_valuetype && value_size) {
      MonoClass *klass = mono_object_get_class(value);
      if (klass && is_valuetype(klass) &&
          value_size(klass, nullptr) == static_cast<int>(sizeof(T)))
        std::memcpy(&result, mono_object_unbox(value), sizeof(T));
    }

    return result;
  } else {
    return T{};
  }
}

inline MonoMethod *find_method(MonoClass *klass, const char *name, int argc) {
  for (; klass;
       klass = mono_class_get_parent ? mono_class_get_parent(klass) : nullptr) {
    if (MonoMethod *method =
            mono_class_get_method_from_name(klass, name, argc))
      return method;
  }

  return nullptr;
}

inline MonoMethod *property_accessor(MonoClass *klass, const char *name,
                                     bool setter) {
  for (; klass;
       klass = mono_class_get_parent ? mono_class_get_parent(klass) : nullptr) {
    if (MonoProperty *property =
            mono_class_get_property_from_name(klass, name))
      return setter ? mono_property_get_set_method(property)
                    : mono_property_get_get_method(property);
  }

  return nullptr;
}

inline MonoObject *invoke_managed(MonoMethod *method, void *instance,
                                  void **args = nullptr, int *ok = nullptr) {
  if (ok)
    *ok = 0;

  if (!method || !mono_runtime_invoke)
    return nullptr;

  MonoObject *exception = nullptr;
  MonoObject *result = mono_runtime_invoke(method, instance, args, &exception);

  if (exception)
    return nullptr;

  if (ok)
    *ok = 1;

  return result;
}

inline MonoObject *invoke_by_desc(MonoClass *klass, const char *description,
                                  void *instance, void *args,
                                  int *ok = nullptr) {
  if (ok)
    *ok = 0;

  if (!klass || !description)
    return nullptr;

  MonoMethodDesc *desc = mono_method_desc_new(description, 1);

  if (!desc)
    return nullptr;

  MonoMethod *method = mono_method_desc_search_in_class(desc, klass);

  mono_method_desc_free(desc);

  return invoke_managed(method, instance, reinterpret_cast<void **>(args), ok);
}

inline MonoObject *get_field_value(MonoObject *instance, const char *name) {
  if (!instance)
    return nullptr;

  static auto get_value_object =
      reinterpret_cast<MonoObject *(*)(MonoDomain *, MonoClassField *,
                                       MonoObject *)>(
          libmono_symbol("mono_field_get_value_object"));

  for (MonoClass *klass = mono_object_get_class(instance); klass;
       klass = mono_class_get_parent ? mono_class_get_parent(klass) : nullptr) {
    if (MonoClassField *field = mono_class_get_field_from_name(klass, name))
      return get_value_object
                 ? get_value_object(Root_Domain, field, instance)
                 : nullptr;
  }

  return nullptr;
}

inline MonoObject *get_property_object(MonoClass *klass, MonoObject *instance,
                                       const char *name) {
  return invoke_managed(property_accessor(klass, name, false), instance,
                        nullptr);
}

inline MonoObject *new_object(MonoClass *klass) {
  return klass && Root_Domain ? mono_object_new(Root_Domain, klass) : nullptr;
}

inline MonoObject *new_instance(MonoClass *klass) {
  MonoRoot object(new_object(klass));

  if (!object.get())
    return nullptr;

  int ok = 0;

  invoke_managed(find_method(klass, ".ctor", 0), object.get(), nullptr, &ok);

  return ok ? object.get() : nullptr;
}

inline MonoImage *get_dll_image(const char *dll_file) {
  return getDLLimage(dll_file);
}

inline MonoClass *pui_class(const char *name_space, const char *klass) {
  return pui_img ? mono_class_from_name(pui_img, name_space, klass) : nullptr;
}

inline MonoClass *mono_class_from_mono_type(MonoType *type) {
  static MonoClass *(*resolve)(MonoType *) = nullptr;
  static bool tried = false;

  if (!tried) {
    tried = true;
    resolve = reinterpret_cast<MonoClass *(*)(MonoType *)>(
        libmono_symbol("mono_class_from_mono_type"));
  }

  return resolve && type ? resolve(type) : nullptr;
}

inline MonoObject *handle_target(uint32_t handle) {
  return handle && mono_gchandle_get_target
             ? mono_gchandle_get_target(handle)
             : nullptr;
}

inline void release_handle(uint32_t *handle) {
  if (!handle)
    return;

  if (*handle)
    mono_gchandle_free(*handle);

  *handle = 0;
}

inline MonoObject *class_type_object(MonoClass *klass) {
  static MonoType *(*class_type)(MonoClass *) = nullptr;
  static MonoObject *(*object_for_type)(MonoDomain *, MonoType *) = nullptr;
  static bool tried = false;

  if (!tried) {
    tried = true;
    class_type = reinterpret_cast<MonoType *(*)(MonoClass *)>(
        libmono_symbol("mono_class_get_type"));
    object_for_type = reinterpret_cast<MonoObject *(*)(MonoDomain *, MonoType *)>(
        libmono_symbol("mono_type_get_object"));
  }

  if (!class_type || !object_for_type || !klass)
    return nullptr;

  return object_for_type(Root_Domain, class_type(klass));
}

inline std::string read_text_file_full(const std::string &path) {
  FILE *file = std::fopen(path.c_str(), "rb");

  if (!file)
    return {};

  std::string out;
  char buffer[16384];
  size_t got;

  while ((got = std::fread(buffer, 1, sizeof(buffer), file)) > 0)
    out.append(buffer, got);

  std::fclose(file);

  return out;
}
