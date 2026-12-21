/* Copyright (C) 2025 OnionHEN / LightningMods */

#include "hooked_funcs.hpp"
#include "external_symbols.hpp"
#include "onpress_policy.hpp"
#include "payload_center.hpp"
#include "progress_dialog.hpp"
#include "plugin_progress.hpp"
#include "payload_progress.hpp"
#include "remote_play.hpp"
#include "connect_page.hpp"
#include "update_card.hpp"
#include "update_progress.hpp"
#include "toolbox_values.hpp"
#include "settings_page_refresh.hpp"
#include "shellui_state.hpp"
#include "toolbox_route.hpp"
#include "x5guard/diag.hpp"
#include "aniketos_shell/folders/folders.hpp"
#include <string>

namespace {

int call_original(MonoObject* instance, MonoObject* element) {
  return oOnPreCreate ? oOnPreCreate(instance, element) : 0;
}

bool ensure_set_value_method() {
  if (set_value_method)
    return true;

  X5Guard::Diag::Scope scope("Toolbox");
  MonoImage* legacy_image = getDLLimage(legacy_dec.c_str());
  if (!legacy_image)
    return false;

  MonoClass* setting_element =
      mono_class_from_name(legacy_image, UI3_dec.c_str(), "SettingElement");
  X5Guard::Diag::Note(X5Guard::Diag::Kind::Class, "Settings UI3 SettingElement",
                      setting_element != nullptr);
  if (!setting_element)
    return false;

  MonoProperty* value_property =
      mono_class_get_property_from_name(setting_element, "Value");
  X5Guard::Diag::Note(X5Guard::Diag::Kind::Field, "SettingElement.Value",
                      value_property != nullptr);
  if (!value_property)
    return false;

  set_value_method = mono_property_get_set_method(value_property);
  X5Guard::Diag::Note(X5Guard::Diag::Kind::Method, "SettingElement.set_Value",
                      set_value_method != nullptr);
  return set_value_method != nullptr;
}

}

int OnPreCreate_Hook(MonoObject* Instance, MonoObject* element) {
  if (!shellui_hooks_are_ready())
    return call_original(Instance, element);

  if (!Instance || !element)
    return call_original(Instance, element);

  aniketos::shellui::settings::bind(Instance);
  const std::string id = GetPropertyValue(element, "Id");

  if (!toolbox::toolbox_owns_settings_page(g_ui.active_page))
    return call_original(Instance, element);

  switch (g_ui.active_page) {
  case toolbox::Page::CheatProgress:
    cheat_progress_bind_page(Instance);
    return call_original(Instance, element);
  case toolbox::Page::PluginProgress:
    plugin_progress_bind_page(Instance);
    return call_original(Instance, element);
  case toolbox::Page::PayloadProgress:
    payload_progress_bind_page(Instance);
    return call_original(Instance, element);
  case toolbox::Page::HenUpdateProgress:
    update_progress_bind_page(Instance);
    return call_original(Instance, element);
  case toolbox::Page::RemotePlay:
    remote_play_bind_page(Instance);
    break;
  case toolbox::Page::Connect:
    connect_bind_page(Instance);
    break;
  case toolbox::Page::HenUpdate:
    update_bind_page(Instance);
    break;
  case toolbox::Page::Payloads:
    aniketos::shellui::payload_center::bind_installed_page(Instance);
    break;
  case toolbox::Page::PayloadAutostart:
    aniketos::shellui::payload_center::bind_autostart_page(Instance);
    break;
  case toolbox::Page::FolderSort:
    folder_sort_bind_page(Instance);
    break;
  case toolbox::Page::DebugSettings:
    if (folder_sort_debug_page_pending())
      folder_sort_bind_page(Instance);
    break;
  default:
    break;
  }

  const std::string value = resolve_toolbox_control_value(id);
  if (!value.empty()) {
    if (!ensure_set_value_method())
      return -1;

    MonoDomain* domain = mono_domain_get ? mono_domain_get() : nullptr;
    if (!domain)
      domain = Root_Domain;
    if (domain && mono_string_new) {
      MonoString* text = mono_string_new(domain, value.c_str());
      if (text) {
        void* args[] = {text};
        mono_runtime_invoke(set_value_method, element, args, nullptr);
      }
    }
  }

  return call_original(Instance, element);
}
