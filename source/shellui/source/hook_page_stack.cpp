/* Copyright (C) 2025 OnionHEN / LightningMods */

#include "hooked_funcs.hpp"

#include "payload_center.hpp"
#include "progress_dialog.hpp"
#include "plugin_progress.hpp"
#include "payload_progress.hpp"
#include "remote_play.hpp"
#include "connect_page.hpp"
#include "update_card.hpp"
#include "shellui_state.hpp"
#include "update_progress.hpp"
#include "dynamic_ui_runtime.hpp"
#include "settings_page_refresh.hpp"
#include "toolbox_route.hpp"
#include "aniketos_shell/folders/folders.hpp"

namespace {

constexpr int kTransitionPop = 2;

}

void SettingPageStackOnPopping_Hook(MonoObject *instance,
                                    MonoObject *outgoing,
                                    MonoObject *incoming) {
  if (shellui_hooks_are_ready() && outgoing) {
    aniketos::shellui::payload_center::release_installed_page(outgoing);
    aniketos::shellui::payload_center::release_autostart_page(outgoing);
    aniketos::shellui::settings::release(outgoing);
    folder_sort_release_page(outgoing);

    if (cheat_progress_handle_popping(outgoing)) {
      g_ui.leave_page(toolbox::Page::CheatProgress);
    } else if (plugin_progress_handle_popping(outgoing)) {
      g_ui.leave_page(toolbox::Page::PluginProgress);
    } else if (payload_progress_handle_popping(outgoing)) {
      g_ui.leave_page(toolbox::Page::PayloadProgress);
    } else if (update_progress_handle_popping(outgoing)) {
      g_ui.leave_page(toolbox::Page::HenUpdateProgress);
    } else if (remote_play_handle_popping(outgoing)) {
      g_ui.leave_page(toolbox::Page::RemotePlay);
    } else if (update_handle_popping(outgoing)) {
      g_ui.leave_page(toolbox::Page::HenUpdate);
    } else if (connect_handle_popping(outgoing)) {
      g_ui.leave_page(toolbox::Page::Connect);
    } else if (g_ui.active_page == toolbox::Page::DynamicPlugin) {
      if (!aniketos::shellui::dynamic_ui::leave_active_page())
        g_ui.leave_page(toolbox::Page::DynamicPlugin);
    } else if (g_ui.active_page == toolbox::Page::PayloadPostInstall) {
      aniketos::shellui::payload_center::clear_post_install_page();
      g_ui.leave_page(toolbox::Page::PayloadPostInstall);
    } else if (toolbox::restores_parent_on_pop(g_ui.active_page)) {
      g_ui.leave_page(g_ui.active_page);
    }
  }

  oSettingPageStackOnPopping(instance, outgoing, incoming);
}

void (*oSettingPageOnActivated)(MonoObject *, int) = nullptr;
void (*oSettingListCleanup)(MonoObject *) = nullptr;

void SettingPageOnActivated_Hook(MonoObject *page, int transition) {
  oSettingPageOnActivated(page, transition);
  if (!shellui_hooks_are_ready() || !page)
    return;

  if (transition == kTransitionPop) {
    aniketos::shellui::settings::refresh(page);
    if (g_ui.active_page == toolbox::Page::Payloads)
      aniketos::shellui::payload_center::bind_installed_page(page);
  }
  aniketos::shellui::payload_center::note_page_activated(page);
}

void SettingListCleanup_Hook(MonoObject *page) {
  if (shellui_hooks_are_ready() && page) {
    aniketos::shellui::settings::release(page);
    aniketos::shellui::payload_center::release_installed_page(page);
    aniketos::shellui::payload_center::release_autostart_page(page);
    folder_sort_release_page(page);
  }
  oSettingListCleanup(page);
}
