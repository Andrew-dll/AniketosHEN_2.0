#pragma once

#include "aniketos_shell/system_ui/system_dialogs.hpp"
#include "aniketos_ui/mono_reflect.hpp"
#include "external_symbols.hpp"
#include "hooked_funcs.hpp"

#include <string>

namespace SystemDialogs {

namespace Reflect = AniketosUI::Reflect;

constexpr const char *kUi3 = "Sce.PlayStation.PUI.UI3";

struct Failure {
  std::string *out;

  bool fail(const std::string &message) {
    if (out)
      *out = message;
    return false;
  }
};

std::string exception_text(MonoObject *exception);

MonoClass *ui3_class(const char *name);
MonoMethod *find_method_taking(MonoClass *klass, const char *name,
                               int parameters, const char *first_type);
MonoMethod *from_string_operator(const char *config_class);
MonoObject *config_from_text(MonoMethod *from_text, const std::string &text,
                             MonoObject **exception);

MonoString *managed_string(const std::string &text);
MonoObject *create(MonoClass *klass);
MonoObject *new_list_for(MonoObject *owner, const char *getter);

bool checked_call(MonoObject *object, const char *name, void *argument,
                  Failure &result);

MonoObject *property_object(MonoObject *object, const char *getter);

template <typename T>
bool property_value(MonoObject *object, const char *getter, T *out) {
  MonoObject *boxed = property_object(object, getter);
  if (!boxed)
    return false;
  *out = *static_cast<T *>(mono_object_unbox(boxed));
  return true;
}

inline bool menu_is_open(MonoObject *menu) {
  bool open = false;
  return property_value(menu, "get_IsOpened", &open) && open;
}

void set_property(MonoObject *object, const char *setter, void *value);
void set_text_property(MonoObject *object, const char *setter,
                       const std::string &text);
void decorate_row(MonoObject *config, const std::string &icon, bool enabled);

MonoObject *host_scene();

void note_native_selection(MonoObject *menu, int index, int section);

}
