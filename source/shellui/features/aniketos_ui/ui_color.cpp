#include "hooked_funcs.hpp"

MonoObject *CreateUIColorBoxed(float r, float g, float b, float a) {
  if (!pui_img || !mono_object_unbox)
    return nullptr;
  MonoClass *color_class =
      mono_class_from_name(pui_img, "Sce.PlayStation.PUI", "UIColor");
  if (!color_class)
    return nullptr;

  MonoObject *boxed = New_Object(color_class);
  if (!boxed)
    return nullptr;
  void *payload = mono_object_unbox(boxed);
  if (!payload)
    return nullptr;

  Invoke<void>(pui_img, color_class, static_cast<MonoObject *>(payload),
               ".ctor", r, g, b, a);
  return boxed;
}
