struct Aside {
  bool waiting = false;
  bool seen = false;
  uint64_t since_ms = 0;
  PageState page{};
};

Aside s_aside;

void step_aside() {
  s_aside = {true, false, MonotonicMs(),
             s_stack.empty() ? PageState{} : s_stack.back()};
  Hide();
}

void ask_reveal(OptionId asking, const char *title, const char *message) {
  SystemDialogs::AlertOptions dialog;
  dialog.style = SystemDialogs::AlertStyle::Popup;
  dialog.title = tr(title);
  dialog.message = tr(message);
  dialog.positive = tr("vsh.info.reveal.show");
  dialog.negative = tr("vsh.info.reveal.cancel");
  Hide();
  if (SystemDialogs::ShowAlert(dialog)) {
    s_confirming = asking;
    return;
  }
  Show();
}

bool needs_action_confirmation(OptionId id) {
  switch (id) {
  case OptionId::ResetConfig:
  case OptionId::RebootConsole:
  case OptionId::PowerOff:
  case OptionId::UnloadStack:
    return true;
  default:
    return false;
  }
}

void request_action_confirmation(const Option &option) {
  SystemDialogs::AlertOptions dialog;
  dialog.style = SystemDialogs::AlertStyle::Popup;
  dialog.title = option.title;
  if (option.id == OptionId::ResetConfig) {
    dialog.message = tr("vsh.reset.confirm");
    dialog.positive = tr("pkg.msg.ok");
    dialog.negative = tr("pkg.msg.cancel");
  } else if (option.id == OptionId::RebootConsole) {
    dialog.message = tr("vsh.power.reboot_confirm");
    dialog.positive = tr("pkg.msg.ok");
    dialog.negative = tr("pkg.msg.cancel");
  } else if (option.id == OptionId::PowerOff) {
    dialog.message = tr("vsh.power.power_off_confirm");
    dialog.positive = tr("pkg.msg.ok");
    dialog.negative = tr("pkg.msg.cancel");
  } else {
    dialog.message = tr("home_menu.unload.confirm");
    dialog.positive = tr("home_menu.unload.yes");
    dialog.negative = tr("home_menu.unload.no");
  }
  Hide();
  if (SystemDialogs::ShowAlert(dialog)) {
    s_confirming = option.id;
    s_confirm_option = option;
    return;
  }
  Show();
}

void reset_vsh_settings() {
  const aniketos::Settings defaults{};
  const int buzzer_volume = g_settings.vsh_buzzer_volume;
  const bool fan_was_enabled = g_settings.enable_fan_speed;
  const bool web_was_enabled = g_settings.services_websrv;
  const bool sh_was_enabled = g_settings.services_shsrv;
  const bool gdb_was_enabled = g_settings.services_gdbsrv;
  const bool rpc_was_enabled = g_settings.services_rpcsrv;
  const bool ftp_was_enabled = g_settings.services_ftpsrv;
  const bool klog_was_enabled = g_settings.services_klogsrv;
  const bool mounts_were_enabled = g_settings.mounts_external;

#define ANIKETOS_SHELL_SETTING_BOOL(name, def) g_settings.name = defaults.name;
#define ANIKETOS_SHELL_SETTING_INT(name, def) g_settings.name = defaults.name;
#define ANIKETOS_SHELL_SETTING_FLOAT(name, def) g_settings.name = defaults.name;
#define ANIKETOS_SHELL_SETTING_STRING(name, def) g_settings.name = defaults.name;
#include <aniketos/shell_menu_settings.def>
#undef ANIKETOS_SHELL_SETTING_BOOL
#undef ANIKETOS_SHELL_SETTING_INT
#undef ANIKETOS_SHELL_SETTING_FLOAT
#undef ANIKETOS_SHELL_SETTING_STRING

  g_settings.overlay_background = defaults.overlay_background;
  g_settings.all_cpu_usage = defaults.all_cpu_usage;
  g_settings.overlay_enabled = defaults.overlay_enabled;
  g_settings.overlay_ram = defaults.overlay_ram;
  g_settings.overlay_cpu = defaults.overlay_cpu;
  g_settings.overlay_gpu = defaults.overlay_gpu;
  g_settings.overlay_ip = defaults.overlay_ip;
  g_settings.overlay_fps = defaults.overlay_fps;
  g_settings.overlay_fan = defaults.overlay_fan;
  g_settings.overlay_pos = defaults.overlay_pos;
  g_settings.enable_fan_speed = defaults.enable_fan_speed;
  g_settings.fan_threshold = defaults.fan_threshold;
  g_settings.services_ftpsrv = defaults.services_ftpsrv;
  g_settings.services_klogsrv = defaults.services_klogsrv;
  g_settings.services_websrv = defaults.services_websrv;
  g_settings.services_shsrv = defaults.services_shsrv;
  g_settings.services_gdbsrv = defaults.services_gdbsrv;
  g_settings.services_rpcsrv = defaults.services_rpcsrv;
  g_settings.mounts_external = defaults.mounts_external;
  if (g_settings.vsh_buzzer_volume != buzzer_volume)
    (void)Buzzer::SetVolume(
        static_cast<Buzzer::Volume>(g_settings.vsh_buzzer_volume));
  if (fan_was_enabled)
    (void)AniketosFan::SetEnabled(g_settings.enable_fan_speed,
                                  g_settings.fan_threshold);
  const auto apply_reset_toggle = [](const char *key, bool before, bool after) {
    if (before == after ||
        !AniketosRuntime::service_available(false, "system-toggle"))
      return;
    std::string response;
    (void)IPC_Client::getInstance(false).SetSystemToggle(key, after, response);
  };
  apply_reset_toggle("websrv", web_was_enabled, g_settings.services_websrv);
  apply_reset_toggle("shsrv", sh_was_enabled, g_settings.services_shsrv);
  apply_reset_toggle("gdbsrv", gdb_was_enabled, g_settings.services_gdbsrv);
  apply_reset_toggle("rpcsrv", rpc_was_enabled, g_settings.services_rpcsrv);
  apply_reset_toggle("ftpsrv", ftp_was_enabled, g_settings.services_ftpsrv);
  apply_reset_toggle("klogsrv", klog_was_enabled, g_settings.services_klogsrv);
  apply_reset_toggle("mounts.external", mounts_were_enabled,
                     g_settings.mounts_external);
  controller_stop_animation();
  PowerIndicator::RestoreNormal();
  reapply_customization();
  AniketosTheme::IconColor::RequestApply();
  Telemetry::SetRefreshSeconds(g_settings.overlay_refresh_seconds);
}

void after_home_toggle(OptionId id, bool on) {
  switch (id) {
  case OptionId::ShellTilesCircular:
    shellui_request_home_reload();
    notify(on ? "notify.vsh.tiles.circular" : "notify.vsh.tiles.stock");
    break;
  case OptionId::GameIconsEnabled:
    shellui_request_home_reload();
    break;
  case OptionId::HomeHideApps:
  case OptionId::HomeTilePsPlus:
  case OptionId::HomeTilePsStore:
  case OptionId::HomeTileDiscover:
  case OptionId::HomeTileAllApps:
  case OptionId::HomeTileWelcome:
  case OptionId::HomeTileLiveTv:
    shellui_request_home_reload();
    break;
  case OptionId::HomeTabToggle:
    if (s_home_tab_detail.kind == HomeTabDetailKind::Custom)
      HomeTabsStore::ToggleVisible(
          std::clamp(s_home_tab_detail.slot, 0,
                     HomeTabsStore::kMaxCustomTabs - 1));
    break;
  default:
    break;
  }
}

void prepare_rail_free_position() {
  if (g_settings.vsh_rail_position == 4)
    return;
  float x = 0.0f;
  float y = 0.0f;
  if (!SweetyPanel::RailReferencePosition(x, y)) {
    constexpr float kRailX[] = {1700.0f, 220.0f, 960.0f, 960.0f};
    constexpr float kRailY[] = {540.0f, 540.0f, 920.0f, 160.0f};
    const int side = std::clamp(g_settings.vsh_rail_position, 0, 3);
    x = kRailX[side];
    y = kRailY[side];
  }
  g_settings.vsh_rail_x = x * s_viewport_width / kReferenceWidth;
  g_settings.vsh_rail_y = y * s_viewport_height / kReferenceHeight;
  enter_free_rail();
}

void after_look_toggle(OptionId id, bool on) {
  if (is_shell_clock_option(id))
    ShellClock::RequestRefresh();
  switch (id) {
  case OptionId::MenuMove:
    if (on) {
      s_rail_moving = false;
      s_last_rail_move_tick_ms = 0;
    }
    break;
  case OptionId::MenuRailMove:
    if (on) {
      s_moving = false;
      s_last_move_tick_ms = 0;
      prepare_rail_free_position();
    }
    break;
  case OptionId::CustomizationEnabled:
    reapply_customization();
    break;
  case OptionId::GlobalThemeEnabled:
    if (on) {
      apply_global_theme(g_settings.vsh_left_r, g_settings.vsh_left_g,
                         g_settings.vsh_left_b);
    } else {
      AniketosTheme::RequestApply();
      AniketosTheme::IconColor::RequestApply();
      ShellClock::RequestRefresh();
    }
    break;
  case OptionId::LogoColorEnabled:
    shellui_request_home_reload_after(1500);
    break;
  case OptionId::ShellBackgroundEnabled:
    if (on) {
      if (g_settings.shell_background_preset ==
          static_cast<int>(AniketosTheme::Preset::Original)) {
        g_settings.shell_background_preset =
            static_cast<int>(AniketosTheme::Preset::Custom);
      }
      AniketosTheme::RequestApply();
    } else {
      AniketosTheme::ApplyPresetToSettings(g_settings,
                                           AniketosTheme::Preset::Original);
      AniketosTheme::NativeShellBackground::DisableImageOverride();
      AniketosTheme::RequestRestore();
    }
    break;
  case OptionId::ShellBackgroundForceHome:
    AniketosTheme::RequestApply();
    break;
  default:
    break;
  }
}

void after_media_toggle(OptionId id, bool on) {
  switch (id) {
  case OptionId::HomeImageEnabled:
    HomeVideo::RestartImage();
    if (on && HomeVideo::Images(true).empty())
      notify("notify.vsh.home_image.none");
    break;
  case OptionId::HomeVideoEnabled:
    HomeVideo::Restart();
    if (on && HomeVideo::Videos(true).empty())
      notify("notify.vsh.home_video.none");
    break;
  case OptionId::HomeVideoRandom:
    HomeVideo::Restart();
    if (on && HomeVideo::Videos(true).empty())
      notify("notify.vsh.home_video.none");
    break;
  case OptionId::HomeImageRandom:
    HomeVideo::RestartImage();
    if (on && HomeVideo::Images(true).empty())
      notify("notify.vsh.home_image.none");
    break;
  case OptionId::CustomFontEnabled:
    if (on && AniketosTheme::CustomFont::Files(true).empty())
      notify("notify.vsh.font.none");
    break;
  case OptionId::AccountAvatarEnabled: {
    const std::vector<std::string> &files = AccountAvatar::Files(true);
    if (on) {
      if (g_settings.account_avatar_path.empty() && !files.empty())
        g_settings.account_avatar_path = files.front();
      g_settings.account_avatar_user = AccountAvatar::SignedInUser();
      if (files.empty())
        notify("notify.vsh.account_avatar.none");
    }
    s_deferred_avatar_refresh = true;
    break;
  }
  case OptionId::DevkitOverlayInfo:
  case OptionId::DevkitOverlayExpired:
    DevkitOverlay::Refresh();
    break;
  default:
    break;
  }
}

const char *system_toggle_key(OptionId id) {
  switch (id) {
  case OptionId::ServiceWeb:
    return "websrv";
  case OptionId::ServiceSh:
    return "shsrv";
  case OptionId::ServiceGdb:
    return "gdbsrv";
  case OptionId::ServiceRpc:
    return "rpcsrv";
  case OptionId::ServiceFtp:
    return "ftpsrv";
  case OptionId::ServiceKlog:
    return "klogsrv";
  case OptionId::MountExternalDrives:
    return "mounts.external";
  default:
    return nullptr;
  }
}

bool apply_system_toggle(const Option &option) {
  const char *key = system_toggle_key(option.id);
  if (!key)
    return false;
  bool &target = toggle_target(option.id);
  const bool wanted = !target;
  const bool disable_presence =
      option.id == OptionId::ServiceRpc && wanted &&
      g_settings.discord_presence_enabled;
  if (disable_presence) {
    g_settings.discord_presence_enabled = false;
    settings_commit(false, true);
  }
  std::string response;
  if (!AniketosRuntime::service_available(false, "system-toggle") ||
      !IPC_Client::getInstance(false).SetSystemToggle(key, wanted, response)) {
    if (disable_presence) {
      g_settings.discord_presence_enabled = true;
      settings_commit(false, true);
    }
    const std::string detail =
        response.empty() ? std::string() : " (" + response + ")";
    notify("notify.vsh.service.failed", option.title.c_str(), detail.c_str());
    return true;
  }
  target = wanted;
  return true;
}

void flip_toggle(OptionId id) {
  bool &target = toggle_target(id);
  const bool wanted = !target;
  if (id == OptionId::FanDynamic) {
    g_settings.fan_threshold =
        std::clamp(g_settings.fan_threshold, aniketos::kFanThresholdMinCelsius,
                   aniketos::kFanThresholdMaxCelsius);
    if (!AniketosFan::SetEnabled(wanted, g_settings.fan_threshold)) {
      notify("notify.fan.adjust_failed");
      return;
    }
  }
  target = wanted;
  if (id == OptionId::IconColorEnabled)
    AniketosTheme::IconColor::RequestApply();
  if (wanted && id == OptionId::PerformanceOverlayCpu)
    g_settings.all_cpu_usage = false;
  else if (wanted && id == OptionId::PerformanceOverlayAllCpuUsage)
    g_settings.overlay_cpu = false;
  after_home_toggle(id, wanted);
  after_look_toggle(id, wanted);
  after_media_toggle(id, wanted);
  leave_global_theme(id);
}

void reset_menu_position() {
  s_moving = false;
  s_last_move_tick_ms = 0;
  g_settings.vsh_menu_position = 1;
  g_settings.vsh_menu_x = s_viewport_valid ? s_viewport_width * 0.5f
                                           : kReferenceWidth * 0.5f;
  g_settings.vsh_menu_y = s_viewport_valid ? s_viewport_height * 0.5f
                                           : kReferenceHeight * 0.5f;
}

void run_settings_action(const Option &option) {
  switch (option.id) {
  case OptionId::DateTimeUpdate:
    ClockSync::RequestSync();
    break;
  case OptionId::ShellRestoreOriginal:
    AniketosTheme::ApplyPresetToSettings(g_settings,
                                         AniketosTheme::Preset::Original);
    AniketosTheme::RequestRestore();
    (void)flush_save();
    notify("notify.vsh.background.restored");
    break;
  case OptionId::GlobalThemeReset: {
    const aniketos::Settings defaults{};
    g_settings.vsh_global_theme_enabled = defaults.vsh_global_theme_enabled;
    g_settings.vsh_left_r = defaults.vsh_left_r;
    g_settings.vsh_left_g = defaults.vsh_left_g;
    g_settings.vsh_left_b = defaults.vsh_left_b;
    g_settings.vsh_color_animation = defaults.vsh_color_animation;
    g_settings.vsh_color_animation_speed = defaults.vsh_color_animation_speed;
    apply_global_theme(defaults.vsh_left_r, defaults.vsh_left_g,
                       defaults.vsh_left_b);
    notify("notify.vsh.look.reset");
    break;
  }
  case OptionId::ShellOutlineReset: {
    const aniketos::Settings defaults{};
    g_settings.shell_tiles_outline_enabled =
        defaults.shell_tiles_outline_enabled;
    g_settings.shell_tiles_outline_sync_background =
        defaults.shell_tiles_outline_sync_background;
    g_settings.shell_tiles_outline_r = defaults.shell_tiles_outline_r;
    g_settings.shell_tiles_outline_g = defaults.shell_tiles_outline_g;
    g_settings.shell_tiles_outline_b = defaults.shell_tiles_outline_b;
    g_settings.shell_tiles_outline_preset =
        defaults.shell_tiles_outline_preset;
    g_settings.shell_tiles_outline_animation =
        defaults.shell_tiles_outline_animation;
    g_settings.shell_tiles_outline_animation_speed =
        defaults.shell_tiles_outline_animation_speed;
    AniketosTheme::RequestApply();
    notify("notify.vsh.look.reset");
    break;
  }
  case OptionId::ShellUIPanelsReset: {
    const aniketos::Settings defaults{};
    g_settings.shell_ui_panels_enabled = defaults.shell_ui_panels_enabled;
    g_settings.shell_ui_panels_r = defaults.shell_ui_panels_r;
    g_settings.shell_ui_panels_g = defaults.shell_ui_panels_g;
    g_settings.shell_ui_panels_b = defaults.shell_ui_panels_b;
    g_settings.shell_ui_panels_strength = defaults.shell_ui_panels_strength;
    g_settings.shell_ui_panels_opacity = defaults.shell_ui_panels_opacity;
    g_settings.shell_ui_panels_animation = defaults.shell_ui_panels_animation;
    g_settings.shell_ui_panels_animation_speed =
        defaults.shell_ui_panels_animation_speed;
    AniketosTheme::RequestApply();
    notify("notify.vsh.look.reset");
    break;
  }
  case OptionId::IconColorReset: {
    const aniketos::Settings defaults{};
    g_settings.system_icon_color_enabled =
        defaults.system_icon_color_enabled;
    g_settings.system_icon_color_r = defaults.system_icon_color_r;
    g_settings.system_icon_color_g = defaults.system_icon_color_g;
    g_settings.system_icon_color_b = defaults.system_icon_color_b;
    g_settings.system_icon_color_animation =
        defaults.system_icon_color_animation;
    g_settings.system_icon_color_animation_speed =
        defaults.system_icon_color_animation_speed;
    AniketosTheme::IconColor::RequestApply();
    notify("notify.vsh.look.reset");
    break;
  }
  case OptionId::SystemBrandingReset: {
    const aniketos::Settings defaults{};
    g_settings.hen_button_icon = defaults.hen_button_icon;
    g_settings.logo_color_enabled = defaults.logo_color_enabled;
    g_settings.logo_color_r = defaults.logo_color_r;
    g_settings.logo_color_g = defaults.logo_color_g;
    g_settings.logo_color_b = defaults.logo_color_b;
    shellui_request_home_reload_after(1500);
    notify("notify.vsh.look.reset");
    break;
  }
  case OptionId::MenuResetLook: {
    const aniketos::Settings defaults{};
    g_settings.vsh_menu_appearance = defaults.vsh_menu_appearance;
    g_settings.vsh_right_r = defaults.vsh_right_r;
    g_settings.vsh_right_g = defaults.vsh_right_g;
    g_settings.vsh_right_b = defaults.vsh_right_b;
    g_settings.vsh_color_animation = defaults.vsh_color_animation;
    g_settings.vsh_color_animation_speed = defaults.vsh_color_animation_speed;
    g_settings.vsh_text_size = defaults.vsh_text_size;
    g_settings.vsh_font_weight = defaults.vsh_font_weight;
    g_settings.vsh_show_controls = defaults.vsh_show_controls;
    g_settings.vsh_menu_scale = defaults.vsh_menu_scale;
    g_settings.vsh_menu_width = defaults.vsh_menu_width;
    g_settings.vsh_menu_opacity = defaults.vsh_menu_opacity;
    g_settings.vsh_menu_particles = defaults.vsh_menu_particles;
    g_settings.vsh_menu_particles_count = defaults.vsh_menu_particles_count;
    g_settings.vsh_menu_particles_speed = defaults.vsh_menu_particles_speed;
    g_settings.vsh_menu_particles_style = defaults.vsh_menu_particles_style;
    g_settings.vsh_rail_horizontal = defaults.vsh_rail_horizontal;
    g_settings.vsh_rail_position = defaults.vsh_rail_position;
    g_settings.vsh_rail_curve = defaults.vsh_rail_curve;
    g_settings.vsh_rail_size = defaults.vsh_rail_size;
    g_settings.vsh_rail_x = defaults.vsh_rail_x;
    g_settings.vsh_rail_y = defaults.vsh_rail_y;
    s_rail_moving = false;
    s_last_rail_move_tick_ms = 0;
    reset_menu_position();
    notify("notify.vsh.look.reset");
    break;
  }
  case OptionId::ResetConfig:
    reset_vsh_settings();
    s_overlay_dirty = true;
    (void)flush_save();
    notify("notify.vsh.config.reset");
    break;
  case OptionId::MenuResetPosition: {
    const aniketos::Settings defaults{};
    g_settings.vsh_rail_horizontal = defaults.vsh_rail_horizontal;
    g_settings.vsh_rail_position = defaults.vsh_rail_position;
    g_settings.vsh_rail_x = defaults.vsh_rail_x;
    g_settings.vsh_rail_y = defaults.vsh_rail_y;
    s_rail_moving = false;
    s_last_rail_move_tick_ms = 0;
    reset_menu_position();
    (void)flush_save();
    break;
  }
  default:
    break;
  }
}

void run_file_scan_action(OptionId id) {
  switch (id) {
  case OptionId::HomeImageRefresh:
    notify("notify.vsh.background.found_count",
           HomeVideo::Images(true).size());
    break;
  case OptionId::CustomFontRefresh: {
    const std::vector<std::string> &fonts =
        AniketosTheme::CustomFont::Files(true);
    if (fonts.empty())
      notify("notify.vsh.font.none");
    else
      notify("notify.vsh.font.found_count", fonts.size());
    break;
  }
  case OptionId::AccountAvatarRefresh: {
    notify("notify.vsh.account_avatar.found_count",
           AccountAvatar::Files(true).size());
    const std::size_t unsupported = AccountAvatar::Unsupported();
    if (unsupported)
      notify("notify.vsh.account_avatar.unsupported", unsupported);
    break;
  }
  case OptionId::HomeVideoRefresh:
    notify("notify.vsh.home_video.found_count",
           HomeVideo::Videos(true).size());
    break;
  default:
    break;
  }
}

void run_buzzer_action(OptionId id) {
  switch (id) {
  case OptionId::BuzzerShort:
    (void)Buzzer::PlayTest(Buzzer::Pattern::Short);
    break;
  case OptionId::BuzzerError:
    (void)Buzzer::PlayTest(Buzzer::Pattern::Error);
    break;
  case OptionId::BuzzerLong:
    (void)Buzzer::PlayTest(Buzzer::Pattern::Long);
    break;
  default:
    break;
  }
}

void run_controller_action(OptionId id) {
  switch (id) {
  case OptionId::ControllerRestore:
    controller_stop_animation();
    controller_stop_vibration();
    if (!controller_restore_player_leds())
      notify("notify.controller.leds_failed");
    g_settings.controller_lightbar_custom = false;
    break;
  case OptionId::ControllerAnimationStop:
    controller_stop_animation();
    g_settings.controller_lightbar_custom = false;
    break;
  case OptionId::VibrationStop:
    controller_stop_vibration();
    break;
  case OptionId::LedRestore:
    if (!controller_restore_player_leds())
      notify("notify.controller.leds_failed");
    break;
  default:
    break;
  }
}

HomeTabs::StockTab stock_tab_for_option(OptionId id) {
  return id == OptionId::HomeTabRenameGames || id == OptionId::HomeTabIconGames
             ? HomeTabs::StockTab::Games
             : HomeTabs::StockTab::Media;
}

HomeTabs::StockTab selected_home_tab() {
  return s_home_tab_detail.kind == HomeTabDetailKind::Games
             ? HomeTabs::StockTab::Games
             : HomeTabs::StockTab::Media;
}

void run_home_action(const Option &option) {
  switch (option.id) {
  case OptionId::HiddenAppShow:
    HiddenApps::Show(option.external_key);
    break;
  case OptionId::HiddenAppsShowAll:
    HiddenApps::ShowAll();
    break;
  case OptionId::HomeTabRenameGames:
  case OptionId::HomeTabRenameMedia:
    step_aside();
    HomeTabs::RequestRename(stock_tab_for_option(option.id));
    break;
  case OptionId::HomeTabRestoreDefaults:
    HomeTabs::RestoreDefaults();
    break;
  case OptionId::HomeTabIconGames:
  case OptionId::HomeTabIconMedia:
    step_aside();
    HomeTabs::RequestIcon(stock_tab_for_option(option.id));
    break;
  case OptionId::HomeTabIconNone: {
    if (s_home_tab_detail.kind == HomeTabDetailKind::Custom) {
      HomeTabsStore::ClearSlotIcon(std::clamp(
          s_home_tab_detail.slot, 0, HomeTabsStore::kMaxCustomTabs - 1));
    } else {
      HomeTabs::ClearStockIcon(selected_home_tab());
    }
    break;
  }
  case OptionId::HomeTabReset:
    if (s_home_tab_detail.kind != HomeTabDetailKind::Custom)
      HomeTabs::ResetStockTab(selected_home_tab());
    break;
  case OptionId::ShellClockReset: {
    const aniketos::Settings defaults{};
    g_settings.shell_clock_enabled = defaults.shell_clock_enabled;
    g_settings.shell_clock_hour_format = defaults.shell_clock_hour_format;
    g_settings.shell_clock_show_seconds = defaults.shell_clock_show_seconds;
    g_settings.shell_clock_show_date = defaults.shell_clock_show_date;
    g_settings.shell_clock_date_order = defaults.shell_clock_date_order;
    g_settings.shell_clock_month_style = defaults.shell_clock_month_style;
    g_settings.shell_clock_weekday_style = defaults.shell_clock_weekday_style;
    g_settings.shell_clock_show_year = defaults.shell_clock_show_year;
    g_settings.shell_clock_date_separator =
        defaults.shell_clock_date_separator;
    g_settings.shell_clock_time_font_size =
        defaults.shell_clock_time_font_size;
    g_settings.shell_clock_date_font_size =
        defaults.shell_clock_date_font_size;
    g_settings.shell_clock_date_spacing = defaults.shell_clock_date_spacing;
    g_settings.shell_clock_time_r = defaults.shell_clock_time_r;
    g_settings.shell_clock_time_g = defaults.shell_clock_time_g;
    g_settings.shell_clock_time_b = defaults.shell_clock_time_b;
    g_settings.shell_clock_date_r = defaults.shell_clock_date_r;
    g_settings.shell_clock_date_g = defaults.shell_clock_date_g;
    g_settings.shell_clock_date_b = defaults.shell_clock_date_b;
    ShellClock::RequestRefresh();
    break;
  }
  case OptionId::GameIconRemove: {
    const std::vector<GameIcons::GameEntry> games = GameIcons::Games(false);
    if (!games.empty()) {
      const GameIcons::GameEntry &game =
          games[std::min(s_game_icon_game, games.size() - 1)];
      if (GameIcons::RemoveGameIcon(game.id))
        shellui_request_home_reload_after(400);
    }
    break;
  }
  case OptionId::HomeTabCreate: {
    const int free_slot = HomeTabsStore::FirstFreeSlot();
    if (free_slot < 0) {
      notify("%s", tr("home_tabs.tab_full"));
      break;
    }
    s_pending_tab_open = free_slot;
    step_aside();
    HomeTabsStore::RequestCreate(free_slot);
    break;
  }
  case OptionId::HomeTabRename:
    step_aside();
    HomeTabsStore::RequestRename(static_cast<int>(option.payload));
    break;
  case OptionId::HomeTabIcon:
    step_aside();
    HomeTabsStore::RequestIcon(static_cast<int>(option.payload));
    break;
  case OptionId::HomeTabDelete:
    if (!HomeTabsStore::CanDeleteSlot(static_cast<int>(option.payload))) {
      notify("%s", tr("home_tabs.last_tab"));
      break;
    }
    step_aside();
    HomeTabsStore::RequestDelete(static_cast<int>(option.payload));
    break;
  case OptionId::HomeTabDeleteGames:
  case OptionId::HomeTabDeleteMedia: {
    const HomeTabsStore::StockRow row =
        option.id == OptionId::HomeTabDeleteGames
            ? HomeTabsStore::StockRow::Games
            : HomeTabsStore::StockRow::Media;
    if (!HomeTabsStore::CanDeleteStock(row)) {
      notify("%s", tr("home_tabs.last_tab"));
      break;
    }
    step_aside();
    HomeTabsStore::RequestDeleteStock(row);
    break;
  }
  case OptionId::FolderNew:
    request_folder_name_keyboard(false, -1);
    break;
  case OptionId::FolderRename:
    request_folder_name_keyboard(true, static_cast<int>(option.payload));
    break;
  case OptionId::FolderDelete: {
    const int index = static_cast<int>(option.payload);
    const std::vector<FolderSummary> folders = folder_list();
    if (index < 0 || static_cast<size_t>(index) >= folders.size())
      break;
    SystemDialogs::AlertOptions dialog;
    dialog.style = SystemDialogs::AlertStyle::Popup;
    dialog.title = tr("vsh.folders.delete");
    dialog.message = toolbox_i18n::format(
        "vsh.folders.delete_message",
        folders[static_cast<size_t>(index)].name.c_str());
    dialog.positive = tr("home_tabs.delete_yes");
    dialog.negative = tr("home_tabs.delete_no");
    Hide();
    if (SystemDialogs::ShowAlert(dialog)) {
      s_confirming = OptionId::FolderDelete;
      s_confirming_folder = index;
      break;
    }
    Show();
    break;
  }
  case OptionId::FolderMoveUp:
  case OptionId::FolderMoveDown: {
    const int index = static_cast<int>(option.payload);
    const int delta = option.id == OptionId::FolderMoveUp ? -1 : 1;
    if (folder_move(index, delta))
      s_folder_detail_index = index + delta;
    break;
  }
  case OptionId::FolderAddGames: {
    s_folder_game_index = -1;
    PageState next{};
    next.page = Page::FolderAddGame;
    s_stack.push_back(next);
    break;
  }
  case OptionId::FolderAddTitle:
    folder_add_title(static_cast<int>(option.payload), option.external_key);
    break;
  case OptionId::FolderGameMoveUp:
  case OptionId::FolderGameMoveDown: {
    const int delta = option.id == OptionId::FolderGameMoveUp ? -1 : 1;
    if (folder_move_title(s_folder_detail_index, s_folder_game_index, delta))
      s_folder_game_index += delta;
    break;
  }
  case OptionId::FolderRemoveTitle:
    if (folder_remove_title_at(s_folder_detail_index, s_folder_game_index)) {
      if (s_stack.size() > 2 && s_stack.back().page == Page::FolderGame)
        s_stack.pop_back();
      s_folder_game_index = -1;
    }
    break;
  case OptionId::HomeTabMoveLeft:
    HomeTabsStore::MoveSlot(static_cast<int>(option.payload), -1);
    break;
  case OptionId::HomeTabMoveRight:
    HomeTabsStore::MoveSlot(static_cast<int>(option.payload), 1);
    break;
  case OptionId::HomeTabStockMoveLeft:
    HomeTabsStore::MoveStock(option.payload == 0 ? HomeTabsStore::StockRow::Games
                                                 : HomeTabsStore::StockRow::Media,
                             -1);
    break;
  case OptionId::HomeTabStockMoveRight:
    HomeTabsStore::MoveStock(option.payload == 0 ? HomeTabsStore::StockRow::Games
                                                 : HomeTabsStore::StockRow::Media,
                             1);
    break;
  case OptionId::ImportFiles:
    if (!g_settings.connect_server_enabled) {
      notify("%s", tr("connect.status.off"));
      break;
    }
    s_big_qr = !s_big_qr;
    break;
  case OptionId::Faq:
    s_big_help = !s_big_help;
    break;
  case OptionId::RefreshHome:
    shellui_request_home_reload();
    notify("notify.vsh.power.home_refreshed");
    break;
  default:
    break;
  }
}

void run_power_action(const Option &option) {
  switch (option.id) {
  case OptionId::RestartShell:
    (void)flush_save();
    Hide();
    if (!AniketosRuntime::service_available(false, "shell-restart") ||
        !IPC_Client::getInstance(false).RestartShellUI())
      notify("notify.vsh.power.failed");
    break;
  case OptionId::RestMode:
    (void)flush_save();
    Hide();
    if (sceApplicationSystemSuspend() != 0)
      notify("notify.vsh.power.failed");
    break;
  case OptionId::RebootConsole:
    (void)flush_save();
    Hide();
    if (sceSystemServiceRequestReboot() != 0)
      notify("notify.vsh.power.failed");
    break;
  case OptionId::PowerOff:
    (void)flush_save();
    Hide();
    if (sceSystemStateMgrTurnOff() != 0)
      notify("notify.vsh.power.failed");
    break;
  case OptionId::UnloadStack:
    (void)flush_save();
    if (AniketosRuntime::service_available(false, "stack-shutdown"))
      IPC_Client::getInstance(false).ShutdownStack();
    break;
  default:
    break;
  }
}

void remember_tab_detail(const Option &option) {
  switch (option.id) {
  case OptionId::HomeTabOpenGames:
    s_home_tab_detail.kind = HomeTabDetailKind::Games;
    s_home_tab_detail.slot = 0;
    break;
  case OptionId::HomeTabOpenMedia:
    s_home_tab_detail.kind = HomeTabDetailKind::Media;
    s_home_tab_detail.slot = 0;
    break;
  case OptionId::HomeTabOpenCustom:
    s_home_tab_detail.kind = HomeTabDetailKind::Custom;
    s_home_tab_detail.slot =
        std::clamp(static_cast<int>(option.payload), 0,
                   HomeTabsStore::kMaxCustomTabs - 1);
    break;
  default:
    break;
  }
}

void activate(const Option &option) {
  switch (option.type) {
  case OptionType::Toggle:
    if (option.id == OptionId::DevkitOverlayInfo &&
        !g_settings.devkit_overlay_info) {
      ask_reveal(option.id, "vsh.devkit.reveal.title",
                 "vsh.devkit.reveal.message");
      return;
    }
    if (apply_system_toggle(option))
      break;
    flip_toggle(option.id);
    break;
  case OptionType::Strings:
  case OptionType::SliderInt:
  case OptionType::SliderFloat:
  case OptionType::ColorSlider:
    change_option(option, 1);
    break;
  case OptionType::Action:
    if (option.id == OptionId::RevealSerialNumber) {
      if (!s_show_serial) {
        ask_reveal(option.id, "vsh.info.reveal.title",
                   "vsh.info.reveal.message");
        return;
      }
      s_show_serial = false;
    }
    run_settings_action(option);
    run_file_scan_action(option.id);
    run_buzzer_action(option.id);
    run_controller_action(option.id);
    run_home_action(option);
    run_power_action(option);
    break;
  default:
    break;
  }
  if (is_overlay_option(option.id))
    s_overlay_dirty = true;
  request_save();
}
