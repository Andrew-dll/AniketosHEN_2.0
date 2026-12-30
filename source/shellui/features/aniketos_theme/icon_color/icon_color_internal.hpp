#pragma once

#include "aniketos_ui/ui_color.hpp"
#include "external_symbols.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace AniketosTheme::IconColor {

using AniketosUI::UIColor;

constexpr uint32_t kStaticAttribute = 0x0010u;
constexpr int kMonoTypeClass = 0x12;

struct ImageFilter {
  MonoClass *box_class = nullptr;
  MonoMethod *setter = nullptr;
  MonoMethod *getter = nullptr;
};
extern ImageFilter s_image_filter;

struct SetterCandidate {
  MonoMethod *setter = nullptr;
  uint64_t address = 0;
  MonoMethod *getter = nullptr;
};

std::string ascii_lower(std::string value);
bool contains(const std::string &value, const char *needle);
std::string type_name(MonoType *type);
const char *class_name(MonoClass *klass);
bool derives_from(MonoClass *klass, MonoClass *ancestor);
MonoProperty *find_property_in_hierarchy(MonoClass *klass, const char *wanted);
MonoType *setter_parameter(MonoMethod *method);
bool uicolor_setter(MonoMethod *method);
bool read_color(MonoMethod *getter, MonoObject *object, UIColor *color);
bool object_disposed(MonoObject *object);
bool is_image_box_descendant(MonoClass *klass);
bool keeps_own_colours(MonoObject *object);
bool widget_should_tint(MonoObject *object);

bool feature_on();
bool system_white(const UIColor &color);
UIColor current_color();
void restart_rainbow();

void track_object(MonoObject *object, MonoMethod *setter,
                  const UIColor &restore);
void note_system_color(MonoObject *object, MonoMethod *setter,
                       const UIColor &color);
bool set_color(MonoMethod *setter, MonoObject *object, UIColor color);
bool tint_image(MonoObject *object);
void leave_untinted(MonoObject *object);
bool being_set(MonoObject *object);
bool tracked(MonoObject *object);

void hook_button_setters(const std::vector<SetterCandidate> &candidates);
void hook_image_setters(const std::vector<SetterCandidate> &candidates);
void hook_image_source_setters(const std::vector<SetterCandidate> &candidates);
void hook_menu_icon_setters(const std::vector<SetterCandidate> &candidates);
void hook_button_icon_setters(const std::vector<SetterCandidate> &candidates);
bool hook_attach_setter(const SetterCandidate &candidate);

void tint_menu_row(MonoObject *row);
void tint_button_icon(MonoObject *button);
void scan_menu_icons(MonoObject *row);
void run_scene_scan();

}

