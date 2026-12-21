#include <aniketos/distribution.h>
#include "aniketos_shell/shell_menu/shell_menu.hpp"
#include "aniketos_shell/system_ui/account_avatar.hpp"
#include "aniketos_shell/system_ui/clock_sync.hpp"
#include "aniketos_shell/system_ui/devkit_overlay.hpp"
#include "aniketos_shell/core/embedded_assets.hpp"
#include "aniketos_shell/rn_scripts/rn_reload.hpp"
#include "aniketos_shell/home/home_tabs_store.hpp"
#include "aniketos_shell/home/home_particles.hpp"
#include "aniketos_shell/home/title_info.hpp"
#include "aniketos_shell/folders/folders.hpp"
#include "aniketos_shell/home/hidden_apps.hpp"
#include "aniketos_shell/home/home_tabs.hpp"
#include "aniketos_shell/home/title_info.hpp"

#include "external_symbols.hpp"
#include "aniketos_shell/hardware/fan_control.hpp"
#include "hooked_funcs.hpp"
#include "ipc.hpp"
#include "aniketos_shell/core/service_available.hpp"
#include "aniketos_theme/clock/shell_clock.hpp"
#include "aniketos_theme/color.hpp"
#include "aniketos_theme/customization.hpp"
#include "aniketos_theme/custom_font.hpp"
#include "aniketos_theme/icon_color.hpp"
#include "aniketos_theme/global_theme.hpp"
#include "aniketos_theme/shell_background.hpp"
#include "aniketos_theme/theme_config.hpp"
#include "aniketos_theme/theme_manager.hpp"
#include "aniketos_ui/home_scene.hpp"
#include "aniketos_ui/menu_style.hpp"
#include "aniketos_ui/mono_reflect.hpp"
#include "aniketos_ui/monotonic_clock.hpp"
#include "aniketos_ui/pui_primitives.hpp"
#include "aniketos_ui/kit/pui_backend.hpp"
#include "sweety_layout.hpp"
#include "aniketos_shell/input/pad_reader.hpp"
#include "aniketos_shell/system_ui/game_icons.hpp"
#include "aniketos_theme/toggle_styles.hpp"
#include "aniketos_shell/home/home_video.hpp"
#include "aniketos_shell/hardware/shell_buzzer.hpp"
#include "aniketos_shell/system_ui/system_dialogs.hpp"
#include "aniketos_shell/hardware/power_indicator.hpp"
#include "aniketos_shell/hardware/telemetry.hpp"
#include "toolbox_i18n.hpp"
#include "aniketos_shell/controller/controller_tools.hpp"
#include "onion_cjson.hpp"
#include "connect_core.hpp"
#include <aniketos/net.h>
#include <aniketos/settings.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <pthread.h>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <utility>
#include <vector>

#include "aniketos_ui/mono_property_cache.hpp"
#define Get_Property AniketosUI::MonoPropertyCache::Get
#define Set_Property AniketosUI::MonoPropertyCache::Set
#define Set_Property_Invoke AniketosUI::MonoPropertyCache::SetInvoke

namespace AniketosShell::ShellMenu::SweetyPanel {
bool RailReferencePosition(float &x, float &y);
}

namespace AniketosShell::ShellMenu {
namespace {

#include "state.inc"
#include "background_catalog.inc"
#include "ui_primitives.inc"
#include "page_model.inc"
#include "settings_actions.inc"
#include "widgets.inc"
#include "legend.inc"
#include "overlay.inc"
#include "clock_date.inc"
#include "sweety_media.inc"
#include "sweety_panel.inc"

namespace {

void release_bound_host(bool remove_managed_nodes) {
  using AniketosUI::Reflect::Release;
  SweetyPanel::Release(remove_managed_nodes);
  if (remove_managed_nodes && s_host) {
    for (const char *name : {kOverlayName, kControlsName, kClockDateName})
      remove_named(s_host, name);
    if (s_clock_layer && !AniketosUI::HomeScene::IsDisposed(s_clock_layer))
      for (MonoObject *widget : {s_widgets.overlay, s_widgets.clock_date, s_widgets.controls})
        if (widget)
          AniketosUI::Pui::Remove(s_pui, widget);
  }
  s_clock_layer = nullptr;
  s_widgets = {};
  s_control_font = nullptr;
  s_clock_date_font = nullptr;
  s_overlay_font = nullptr;
  Release(s_control_font_handle);
  Release(s_clock_date_font_handle);
  Release(s_overlay_font_handle);
  s_control_font_handle = 0;
  s_clock_date_font_handle = 0;
  s_clock_date_font_size = 0;
  s_overlay_font_handle = 0;
  s_overlay_font_size = 0;
  release_widgets();
  Release(s_host_handle);
  s_host = nullptr;
  s_attached = false;
  s_moving = false;
  s_last_move_tick_ms = 0;
  s_rail_moving = false;
  s_last_rail_move_tick_ms = 0;
  s_show_serial = false;
  s_confirming = OptionId::None;
  s_confirming_folder = -1;
  s_confirm_option = Option{};
  s_menu_color_frame_ms = 0;
  s_menu_color_frame_valid = false;
  Telemetry::SetLiveView(false);
  s_overlay_dirty = true;
}

void sample_menu_color_clock(uint64_t now) {
  s_menu_color_frame_ms = active_menu_color_frame_ms();
  s_global_color_sample_ms = now;
  s_menu_color_frame_valid = true;
}

void clamp_menu_position() {
  g_settings.vsh_menu_x = std::clamp(g_settings.vsh_menu_x, 0.0f, s_viewport_width);
  g_settings.vsh_menu_y = std::clamp(g_settings.vsh_menu_y, 0.0f, s_viewport_height);
}

void clamp_rail_position() {
  g_settings.vsh_rail_x = std::clamp(g_settings.vsh_rail_x, 0.0f, s_viewport_width);
  g_settings.vsh_rail_y = std::clamp(g_settings.vsh_rail_y, 0.0f, s_viewport_height);
}

void poll_confirmation() {
  if (s_confirming == OptionId::None)
    return;
  int button = -1;
  if (!SystemDialogs::PollAlert(&button))
    return;
  const OptionId confirming = s_confirming;
  const bool agreed = button == 0;
  const int confirming_folder = s_confirming_folder;
  const Option pending = s_confirm_option;
  s_confirming = OptionId::None;
  s_confirming_folder = -1;
  s_confirm_option = Option{};
  if (confirming == OptionId::RevealSerialNumber) {
    s_show_serial = agreed;
  } else if (confirming == OptionId::DevkitOverlayInfo && agreed) {
    g_settings.devkit_overlay_info = true;
    request_save();
    DevkitOverlay::Refresh();
  } else if (confirming == OptionId::FolderDelete && agreed) {
    const int index = confirming_folder;
    if (folder_delete_index(index)) {
      if (s_stack.size() > 1 && s_stack.back().page == Page::FolderDetail)
        s_stack.pop_back();
      s_folder_detail_index = -1;
      s_folder_game_index = -1;
    }
  } else if (agreed && needs_action_confirmation(confirming)) {
    activate(pending);
    if (confirming == OptionId::ResetConfig ||
        confirming == OptionId::UnloadStack)
      Show();
    return;
  }
  Show();
}

void come_back_after_dialog(uint64_t now) {
  if (!s_aside.waiting)
    return;
  if (IsVisible()) {
    s_aside.waiting = false;
    return;
  }
  if (SystemDialogs::PromptOpen() || SystemDialogs::AlertPending()) {
    s_aside.seen = true;
    return;
  }
  if (!s_aside.seen && now - s_aside.since_ms < 1500)
    return;
  s_aside.waiting = false;
  if (s_stack.size() > 1 && s_stack.back().page == Page::HomeTabDetail) {
    bool gone = false;
    if (s_home_tab_detail.kind == HomeTabDetailKind::Custom)
      gone = !HomeTabsStore::SlotUsed(s_home_tab_detail.slot);
    else if (s_home_tab_detail.kind == HomeTabDetailKind::Games)
      gone = !HomeTabsStore::StockVisible(HomeTabsStore::StockRow::Games);
    else if (s_home_tab_detail.kind == HomeTabDetailKind::Media)
      gone = !HomeTabsStore::StockVisible(HomeTabsStore::StockRow::Media);
    if (gone)
      s_stack.pop_back();
  }
  if (s_pending_tab_open >= 0) {
    const int slot = s_pending_tab_open;
    s_pending_tab_open = -1;
    if (!s_stack.empty() && s_stack.back().page == Page::HomeTabs &&
        HomeTabsStore::SlotUsed(slot)) {
      s_home_tab_detail.kind = HomeTabDetailKind::Custom;
      s_home_tab_detail.slot = slot;
      PageState next{};
      next.page = Page::HomeTabDetail;
      s_stack.push_back(next);
    }
  }
  Show();
  if (IsVisible() && !s_stack.empty() && s_stack.back().page == s_aside.page.page)
    s_stack.back() = s_aside.page;
}

void leave_deleted_tab() {
  if (!SweetyPanel::s_open || s_stack.size() <= 1 ||
      s_stack.back().page != Page::HomeTabDetail)
    return;
  bool gone = false;
  if (s_home_tab_detail.kind == HomeTabDetailKind::Custom)
    gone = !HomeTabsStore::SlotUsed(s_home_tab_detail.slot);
  else if (s_home_tab_detail.kind == HomeTabDetailKind::Games)
    gone = !HomeTabsStore::StockVisible(HomeTabsStore::StockRow::Games);
  else if (s_home_tab_detail.kind == HomeTabDetailKind::Media)
    gone = !HomeTabsStore::StockVisible(HomeTabsStore::StockRow::Media);
  if (!gone)
    return;
  s_stack.pop_back();
  SweetyPanel::Refresh();
}

void move_menu_with_stick(uint64_t now) {
  if (!IsVisible()) {
    s_last_move_tick_ms = 0;
    s_last_rail_move_tick_ms = 0;
    return;
  }
  if (!s_moving && !s_rail_moving)
    return;
  float stick_x = 0.0f;
  float stick_y = 0.0f;
  Input::ReadLeftStick(stick_x, stick_y);
  constexpr float kMoveSpeed = 720.0f;
  if (s_moving) {
    if (!s_last_move_tick_ms)
      s_last_move_tick_ms = now;
    const float delta_seconds = std::min(
        0.05f, static_cast<float>(now - s_last_move_tick_ms) / 1000.0f);
    s_last_move_tick_ms = now;
    if (std::fabs(stick_x) > 0.001f || std::fabs(stick_y) > 0.001f) {
      g_settings.vsh_menu_x += stick_x * kMoveSpeed * delta_seconds;
      g_settings.vsh_menu_y += stick_y * kMoveSpeed * delta_seconds;
      clamp_menu_position();
    }
  }
  if (s_rail_moving) {
    if (!s_last_rail_move_tick_ms)
      s_last_rail_move_tick_ms = now;
    const float delta_seconds = std::min(
        0.05f,
        static_cast<float>(now - s_last_rail_move_tick_ms) / 1000.0f);
    s_last_rail_move_tick_ms = now;
    if (std::fabs(stick_x) > 0.001f || std::fabs(stick_y) > 0.001f) {
      g_settings.vsh_rail_x += stick_x * kMoveSpeed * delta_seconds;
      g_settings.vsh_rail_y += stick_y * kMoveSpeed * delta_seconds;
      clamp_rail_position();
    }
  }
}

void handle_move_input(uint32_t buttons_down) {
  clamp_menu_position();
  clamp_rail_position();
  if (buttons_down & (Cross | Circle)) {
    s_moving = false;
    s_last_move_tick_ms = 0;
    s_rail_moving = false;
    s_last_rail_move_tick_ms = 0;
    request_save();
  }
}

}

void Initialize() {
  ensure_background_directory();
  g_settings.shell_background_image_enabled = false;
  (void)AniketosUI::Pui::Resolve(s_pui, pui_img, retain_pui_widget, nullptr);
  s_widget_class = s_pui.widget;
  s_pui_home = s_pui;
  if (pui_img && mono_class_from_name) {
    constexpr const char *kUI3 = "Sce.PlayStation.PUI.UI3";
    s_pui_home.widget = mono_class_from_name(pui_img, kUI3, "Widget");
    s_pui_home.panel = mono_class_from_name(pui_img, kUI3, "Panel");
    s_pui_home.label = mono_class_from_name(pui_img, kUI3, "Label");
    s_pui_home.image_box = mono_class_from_name(pui_img, kUI3, "ImageBox");
  }
  Telemetry::SetRefreshSeconds(g_settings.overlay_refresh_seconds);
}

void BindHost(MonoObject *root) {
  if (root == s_host)
    return;
  UnbindHost();
  if (root && mono_gchandle_new) {
    s_host_handle = mono_gchandle_new(root, true);
    if (!s_host_handle)
      return;
  }
  s_host = root;
  ++s_host_generation;
  if (s_host && s_widget_class) {
    const float width = Get_Property<float>(s_widget_class, s_host, "Width");
    const float height = Get_Property<float>(s_widget_class, s_host, "Height");
    s_viewport_valid = width > 100.0f && height > 100.0f;
    if (s_viewport_valid) {
      s_viewport_width = width;
      s_viewport_height = height;
    }
  }
}

void UnbindHost() {
  release_bound_host(true);
}

void EnterGameSession() {
  if (s_game_session)
    return;
  s_shell_stack = s_stack;
  release_bound_host(true);
  s_stack.clear();
  s_stack.push_back(PageState{});
  s_game_session = true;
}

void LeaveGameSession() {
  if (!s_game_session)
    return;
  release_bound_host(false);
  s_stack = s_shell_stack;
  s_game_session = false;
  s_overlay_dirty = true;
}

void Show() {
  if (s_game_session)
    return;
  (void)SweetyPanel::Show();
}

void Hide() {
  const bool was_open = SweetyPanel::s_open;
  SweetyPanel::Hide();
  if (!was_open)
    return;
  s_moving = false;
  s_last_move_tick_ms = 0;
  s_rail_moving = false;
  s_last_rail_move_tick_ms = 0;
  s_show_serial = false;
}

void Toggle() {
  if (SweetyPanel::s_open)
    Hide();
  else
    Show();
}

void Tick() {
  if (!s_host)
    return;
  const uint64_t now = MonotonicMs();
  sample_menu_color_clock(now);
  create_widgets();
  move_menu_with_stick(now);
  leave_deleted_tab();
  const bool store_changed = HomeTabsStore::ConsumeUiChange();
  const bool tabs_changed = HomeTabs::ConsumeUiChange();
  if (store_changed || tabs_changed)
    SweetyPanel::Refresh();
  const bool live_page =
      SweetyPanel::s_open && !s_stack.empty() &&
      (s_stack.back().page == Page::Fan ||
       s_stack.back().page == Page::Information);
  Telemetry::SetLiveView(live_page);
  SweetyPanel::Tick();
  if (!SweetyPanel::s_open) {
    if (s_deferred_avatar_refresh) {
      s_deferred_avatar_refresh = false;
      AccountAvatar::Refresh();
    }
  }
  poll_confirmation();
  come_back_after_dialog(now);
  sync_clock_layer();
  update_clock_date();
  update_overlay_fade();
  update_controls();
  if (s_controls_settle_frames > 0)
    --s_controls_settle_frames;
  static bool power_indicator_color_applied = false;
  if (!power_indicator_color_applied) {
    PowerIndicator::SetColor(static_cast<PowerIndicator::Color>(
        std::clamp(g_settings.vsh_power_indicator_color, 0, 2)));
    power_indicator_color_applied = true;
  }
  if (s_save_pending && now >= s_save_due_ms)
    (void)flush_save();
  const uint64_t sampled_at_ms = Telemetry::SampledAtMs();
  if (s_overlay_dirty || sampled_at_ms != s_last_overlay_sample) {
    update_overlay();
    s_overlay_dirty = false;
  }
}

void HandleInput(uint32_t buttons_down) {
  if (!SweetyPanel::s_open || s_stack.empty())
    return;
  if (s_moving || s_rail_moving) {
    handle_move_input(buttons_down);
    return;
  }
  SweetyPanel::HandleInput(buttons_down);
}

bool IsVisible() {
  return SweetyPanel::s_open;
}

bool IsClosing() {
  return !SweetyPanel::s_open && SweetyPanel::s_layout &&
         !SweetyPanel::s_layout->Closed();
}

bool IsAttached() {
  return s_attached;
}

#include "remote.inc"

}
