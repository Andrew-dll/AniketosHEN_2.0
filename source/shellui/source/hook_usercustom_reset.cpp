/* Copyright (C) 2025 OnionHEN / LightningMods */

#include "external_symbols.hpp"
#include "hooked_funcs.hpp"
#include "progress_dialog.hpp"
#include "plugin_progress.hpp"
#include "payload_progress.hpp"
#include "shellui_state.hpp"
#include "update_progress.hpp"
#include "update_card.hpp"
#include "connect_page.hpp"
#include "x5guard/diag.hpp"

namespace {

MonoObject *get_setting_element(MonoObject *instance) {
  MonoImage *legacy_image = getDLLimage(legacy_dec.c_str());
  if (!legacy_image)
    return nullptr;

  MonoClass *base_class =
      mono_class_from_name(legacy_image, UI3_dec.c_str(), "ElementUIBase");
  if (!base_class)
    return nullptr;

  MonoProperty *property =
      mono_class_get_property_from_name(base_class, "Element");
  if (!property)
    return nullptr;

  MonoMethod *getter = mono_property_get_get_method(property);
  if (!getter)
    return nullptr;

  MonoObject *exception = nullptr;
  MonoObject *element = mono_runtime_invoke(getter, instance, nullptr, &exception);
  return exception ? nullptr : element;
}

bool attaches_page_panel(toolbox::Page page) {
  return page == toolbox::Page::CheatProgress ||
         page == toolbox::Page::PluginProgress ||
         page == toolbox::Page::PayloadProgress ||
         page == toolbox::Page::HenUpdateProgress ||
         page == toolbox::Page::HenUpdate ||
         page == toolbox::Page::Connect;
}

}

void UserCustomElementReset_Hook(MonoObject *instance, MonoObject *item) {
  oUserCustomElementReset(instance, item);

  if (!shellui_hooks_are_ready() || !instance || !item)
    return;

  const toolbox::Page page = g_ui.active_page;
  if (!attaches_page_panel(page))
    return;

  MonoObject *element = get_setting_element(instance);
  if (!element) {
    X5Guard::Diag::Note(X5Guard::Diag::Kind::Field, "ElementUIBase.Element", false,
                        "getter missing or threw", "ProgressPanel");
    return;
  }
  const std::string id = GetPropertyValue(element, "Id");

  if (page == toolbox::Page::CheatProgress) {
    cheat_progress_attach_panel(id, item);
  } else if (page == toolbox::Page::PluginProgress) {
    plugin_progress_attach_panel(id, item);
  } else if (page == toolbox::Page::PayloadProgress) {
    payload_progress_attach_panel(id, item);
  } else if (page == toolbox::Page::HenUpdateProgress) {
    update_progress_attach_panel(id, item);
  } else if (page == toolbox::Page::HenUpdate) {
    update_attach_card(id, item);
  } else if (page == toolbox::Page::Connect) {
    connect_attach_card(id, item);
  }
}

