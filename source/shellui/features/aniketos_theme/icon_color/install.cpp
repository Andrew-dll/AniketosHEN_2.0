#include "icon_color_internal.hpp"

#include "aniketos_theme/icon_color.hpp"
#include "hooked_funcs.hpp"
#include "x5guard/diag.hpp"
#include <algorithm>
#include <cstring>
#include <initializer_list>
#include <string>

namespace AniketosTheme::IconColor {

ImageFilter s_image_filter;

namespace {

constexpr const char *kUi3Namespace = "Sce.PlayStation.PUI.UI3";
constexpr uint32_t kTypeDefTable = 2;
constexpr uint32_t kTypeDefTokenBase = 0x02000000u;
constexpr int kMonoTypeString = 0x0e;
constexpr int kMonoTypeObject = 0x1c;

bool reflection_available() {
  return mono_image_get_table_info && mono_table_info_get_rows &&
         mono_class_get && mono_class_from_name && mono_method_signature &&
         mono_signature_get_param_count && mono_signature_get_params &&
         mono_signature_get_return_type && mono_type_get_name &&
         mono_class_get_name && mono_class_get_parent &&
         mono_class_get_property_from_name && mono_property_get_set_method &&
         mono_property_get_get_method && mono_object_get_class &&
         mono_class_get_field_from_name && mono_runtime_invoke &&
         mono_object_unbox && mono_free && mono_compile_method;
}

MonoClass *ui3_class(MonoImage *pui, const char *name) {
  return mono_class_from_name(pui, kUi3Namespace, name);
}

MonoClass *type_def_class(MonoImage *pui, int row) {
  return mono_class_get(pui, kTypeDefTokenBase | static_cast<uint32_t>(row));
}

MonoClass *find_pui_class(MonoImage *pui, int rows, const char *name) {
  if (MonoClass *exact = ui3_class(pui, name))
    return exact;
  for (int row = 1; row <= rows; ++row) {
    MonoClass *klass = type_def_class(pui, row);
    const char *candidate = class_name(klass);
    if (candidate && std::strcmp(candidate, name) == 0)
      return klass;
  }
  return nullptr;
}

bool hookable_instance(MonoMethod *method, MonoClass *klass) {
  if (!method)
    return false;
  const char *declaring = class_name(method->klass ? method->klass : klass);
  if (!declaring || std::strchr(declaring, '`'))
    return false;
  if (mono_method_get_flags) {
    uint32_t flags = 0;
    if ((mono_method_get_flags(method, &flags) & kStaticAttribute) != 0)
      return false;
  }
  return true;
}

bool reference_setter(MonoMethod *method, MonoClass *klass, bool allow_object) {
  if (!hookable_instance(method, klass))
    return false;
  MonoType *param = setter_parameter(method);
  if (!param)
    return false;
  return param->type == kMonoTypeClass || param->type == kMonoTypeString ||
         (allow_object && param->type == kMonoTypeObject);
}

void add_color_setter(MonoClass *klass, const char *property_name,
                      std::vector<SetterCandidate> &candidates) {
  MonoProperty *property =
      mono_class_get_property_from_name(klass, property_name);
  MonoMethod *setter =
      property ? mono_property_get_set_method(property) : nullptr;
  if (!setter || !uicolor_setter(setter) || !hookable_instance(setter, klass))
    return;
  const uint64_t address = mono_compile_method(setter);
  if (address)
    candidates.push_back(
        {setter, address, mono_property_get_get_method(property)});
}

void add_object_setter(MonoClass *klass, const char *property_name,
                       std::vector<SetterCandidate> &candidates) {
  MonoProperty *property = find_property_in_hierarchy(klass, property_name);
  if (!property)
    return;
  MonoMethod *setter = mono_property_get_set_method(property);
  if (!reference_setter(setter, klass, false))
    return;
  const uint64_t address = mono_compile_method(setter);
  if (address)
    candidates.push_back({setter, address, nullptr});
}

void choose_image_filter(MonoClass *image_box,
                         const std::vector<SetterCandidate> &images) {
  MonoProperty *filter = find_property_in_hierarchy(image_box, "FilterColor");
  MonoMethod *setter = filter ? mono_property_get_set_method(filter) : nullptr;
  if (setter && uicolor_setter(setter)) {
    s_image_filter = {image_box, setter, mono_property_get_get_method(filter)};
  } else if (!images.empty()) {
    s_image_filter = {image_box, images.front().setter, images.front().getter};
  }
}

void hook_image_sources(MonoImage *pui, int rows) {
  std::vector<SetterCandidate> candidates;
  for (const char *type : {"ImageBox", "ImageQuad", "ImageBasemat",
                           "AnimationImageBox", "IconImageBox"}) {
    if (MonoClass *klass = find_pui_class(pui, rows, type))
      add_object_setter(klass, "Image", candidates);
  }
  hook_image_source_setters(candidates);
}

uint64_t externally_owned_row_icon_setter(MonoImage *pui, int rows) {
  if (!MenuListItem_SetIconImage || !mono_class_get_method_from_name)
    return 0;
  MonoClass *item = find_pui_class(pui, rows, "MenuListItem");
  MonoMethod *setter =
      item ? mono_class_get_method_from_name(item, "set_IconImage", 1)
           : nullptr;
  return setter ? mono_compile_method(setter) : 0;
}

void hook_menu_icons(MonoImage *pui, int rows) {
  std::vector<SetterCandidate> candidates;
  for (const char *type : {"MenuListButton", "MenuListSubmenu",
                           "MenuListSelectable", "MenuListDropdown",
                           "MenuListCustom", "MenuListItem"}) {
    MonoClass *klass = find_pui_class(pui, rows, type);
    if (!klass)
      continue;
    for (const char *property : {"IconUri", "IconImage"})
      add_object_setter(klass, property, candidates);
  }
  if (const uint64_t owned = externally_owned_row_icon_setter(pui, rows)) {
    candidates.erase(
        std::remove_if(candidates.begin(), candidates.end(),
                       [owned](const SetterCandidate &candidate) {
                         return candidate.address == owned;
                       }),
        candidates.end());
  }
  hook_menu_icon_setters(candidates);
}

void hook_button_icons(MonoImage *pui, int rows) {
  std::vector<SetterCandidate> candidates;
  if (MonoClass *klass = find_pui_class(pui, rows, "Button")) {
    for (const char *property : {"IconImage", "IconUri"})
      add_object_setter(klass, property, candidates);
  }
  hook_button_icon_setters(candidates);
}

bool hook_widget_attach(MonoClass *widget) {
  for (const char *property_name : {"Parent", "ParentWidget"}) {
    MonoProperty *property =
        find_property_in_hierarchy(widget, property_name);
    MonoMethod *setter =
        property ? mono_property_get_set_method(property) : nullptr;
    if (!reference_setter(setter, widget, true))
      continue;
    const uint64_t address = mono_compile_method(setter);
    if (address && hook_attach_setter({setter, address, nullptr}))
      return true;
  }
  return false;
}

}

void Install(MonoImage *pui) {
  namespace Diag = X5Guard::Diag;
  Diag::Scope scope("IconColor");
  if (!pui) {
    Diag::FeatureOff("IconColor", "PUI image not loaded");
    return;
  }
  if (!reflection_available()) {
    Diag::FeatureOff("IconColor", "mono metadata/table exports unresolved");
    return;
  }
  MonoClass *widget = ui3_class(pui, "Widget");
  MonoClass *image_box = ui3_class(pui, "ImageBox");
  const MonoTableInfo *table = mono_image_get_table_info(pui, kTypeDefTable);
  const int rows = table ? mono_table_info_get_rows(table) : 0;
  std::vector<SetterCandidate> buttons;
  std::vector<SetterCandidate> images;
  for (int row = 1; row <= rows; ++row) {
    MonoClass *klass = type_def_class(pui, row);
    if (!klass)
      continue;
    add_color_setter(klass, "IconFilterColor", buttons);
    if (derives_from(klass, image_box))
      add_color_setter(klass, "FilterColor", images);
  }
  const std::string found = "TypeDef rows " + std::to_string(rows) +
                            ", IconFilterColor setters " +
                            std::to_string(buttons.size()) +
                            ", ImageBox FilterColor setters " +
                            std::to_string(images.size());
  Diag::Note(Diag::Kind::Other, "PUI colour setters",
             !buttons.empty() || !images.empty(), found);
  if (buttons.empty() && images.empty())
    Diag::FeatureOff("IconColor", "no colour setter in PUI: " + found);
  choose_image_filter(image_box, images);
  hook_button_setters(buttons);
  hook_image_setters(images);
  hook_image_sources(pui, rows);
  hook_menu_icons(pui, rows);
  hook_button_icons(pui, rows);
  hook_widget_attach(widget);
}

}
