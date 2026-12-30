bool &toggle_target(OptionId id) {
  switch (id) {
  case OptionId::GlobalThemeEnabled: return g_settings.vsh_global_theme_enabled;
  case OptionId::OverlayEnabled: return g_settings.home_osd_enabled;
  case OptionId::OverlayFps: return g_settings.home_osd_fps;
  case OptionId::OverlayResolution: return g_settings.overlay_resolution;
  case OptionId::OverlayCpu: return g_settings.home_osd_cpu;
  case OptionId::OverlaySoc: return g_settings.home_osd_gpu;
  case OptionId::OverlayFan: return g_settings.home_osd_fan;
  case OptionId::OverlayRam: return g_settings.home_osd_ram;
  case OptionId::OverlayFreeRam: return g_settings.overlay_free_ram;
  case OptionId::OverlayStorage: return g_settings.overlay_storage;
  case OptionId::OverlayFirmware: return g_settings.overlay_firmware;
  case OptionId::OverlayUptime: return g_settings.overlay_uptime;
  case OptionId::OverlayIp: return g_settings.home_osd_ip;
  case OptionId::PerformanceOverlayEnabled: return g_settings.overlay_enabled;
  case OptionId::PerformanceOverlayBackground:
    return g_settings.overlay_background;
  case OptionId::PerformanceOverlayAllCpuUsage:
    return g_settings.all_cpu_usage;
  case OptionId::PerformanceOverlayCpu: return g_settings.overlay_cpu;
  case OptionId::PerformanceOverlayGpu: return g_settings.overlay_gpu;
  case OptionId::PerformanceOverlayRam: return g_settings.overlay_ram;
  case OptionId::PerformanceOverlayIp: return g_settings.overlay_ip;
  case OptionId::PerformanceOverlayFps: return g_settings.overlay_fps;
  case OptionId::PerformanceOverlayFan: return g_settings.overlay_fan;
  case OptionId::ShellBackgroundEnabled:
    return g_settings.shell_background_enabled;
  case OptionId::ShellBackgroundForceHome:
    return g_settings.shell_background_force_home;
  case OptionId::ShellBackgroundPs3Waves:
    return g_settings.shell_background_ps3_waves;
  case OptionId::ShellTilesCircular: return g_settings.shell_tiles_circular;
  case OptionId::GameIconsEnabled: return g_settings.game_icons_enabled;
  case OptionId::HomeTabToggle: return s_home_tab_visible;
  case OptionId::HomeHideApps: return g_settings.home_hide_apps;
  case OptionId::HomeTilePsPlus: return g_settings.home_tile_ps_plus;
  case OptionId::HomeTilePsStore: return g_settings.home_tile_ps_store;
  case OptionId::HomeTileDiscover: return g_settings.home_tile_discover;
  case OptionId::HomeTileAllApps: return g_settings.home_tile_all_apps;
  case OptionId::HomeTileWelcome: return g_settings.home_tile_welcome;
  case OptionId::HomeTileLiveTv: return g_settings.home_tile_live_tv;
  case OptionId::OskGlyphKey: return g_settings.osk_glyph_key;
  case OptionId::OskEmoji: return g_settings.osk_emoji;
  case OptionId::MouseControl: return g_settings.mouse_control_enabled;
  case OptionId::ShellTilesOutlineEnabled:
    return g_settings.shell_tiles_outline_enabled;
  case OptionId::ShellTilesOutlineSyncBackground:
    return g_settings.shell_tiles_outline_sync_background;
  case OptionId::ShellClockEnabled: return g_settings.shell_clock_enabled;
  case OptionId::HomeVideoEnabled: return g_settings.home_video_enabled;
  case OptionId::HomeVideoRandom: return g_settings.home_video_random;
  case OptionId::HomeVideoSound: return g_settings.home_video_sound;
  case OptionId::HomeImageEnabled: return g_settings.home_image_enabled;
  case OptionId::HomeImageRandom: return g_settings.home_image_random;
  case OptionId::HomeBackgroundFade: return g_settings.home_background_fade;
  case OptionId::CustomFontEnabled: return g_settings.custom_font_enabled;
  case OptionId::PadSpeakerMirror: return g_settings.pad_speaker_mirror;
  case OptionId::Ds4InPs5Games: return g_settings.ds4_in_ps5_games;
  case OptionId::AccountAvatarEnabled:
    return g_settings.account_avatar_enabled;
  case OptionId::DevkitOverlayInfo: return g_settings.devkit_overlay_info;
  case OptionId::DevkitOverlayExpired:
    return g_settings.devkit_overlay_expired;
  case OptionId::HomeParticlesEnabled:
    return g_settings.home_particles_enabled;
  case OptionId::ShellClockSeconds:
    return g_settings.shell_clock_show_seconds;
  case OptionId::ShellClockDate: return g_settings.shell_clock_show_date;
  case OptionId::ShellClockYear: return g_settings.shell_clock_show_year;
  case OptionId::ShellUIPanelsEnabled:
    return g_settings.shell_ui_panels_enabled;
  case OptionId::IconColorEnabled:
    return g_settings.system_icon_color_enabled;
  case OptionId::MenuControls: return g_settings.vsh_show_controls;
  case OptionId::MenuParticles: return g_settings.vsh_menu_particles;
  case OptionId::CustomizationEnabled:
    return g_settings.shell_customization_enabled;
  case OptionId::FanDynamic: return g_settings.enable_fan_speed;
  case OptionId::DateTimeAuto: return g_settings.datetime_auto;
  case OptionId::DiscClosePlayer: return g_settings.disc_close_player;
  case OptionId::DiscEject: return g_settings.disc_eject;
  case OptionId::ServiceWeb: return g_settings.services_websrv;
  case OptionId::ServiceSh: return g_settings.services_shsrv;
  case OptionId::ServiceGdb: return g_settings.services_gdbsrv;
  case OptionId::ServiceRpc: return g_settings.services_rpcsrv;
  case OptionId::ServiceFtp: return g_settings.services_ftpsrv;
  case OptionId::ServiceKlog: return g_settings.services_klogsrv;
  case OptionId::MountExternalDrives: return g_settings.mounts_external;
  case OptionId::LogoColorEnabled: return g_settings.logo_color_enabled;
  case OptionId::MenuMove:
    return s_moving;
  case OptionId::MenuRailMove:
    return s_rail_moving;
  default: return s_moving;
  }
}

float menu_position_x(int position) {
  constexpr float kPositions[] = {300.0f, 960.0f, 1620.0f};
  const float width = s_viewport_valid ? s_viewport_width : kReferenceWidth;
  return kPositions[std::clamp(position, 0, 2)] * width / kReferenceWidth;
}

int &int_target(OptionId id) {
  switch (id) {
  case OptionId::MenuPosition: return g_settings.vsh_menu_position;
  case OptionId::MenuRailPosition: return g_settings.vsh_rail_position;
  case OptionId::GlobalThemeAnimation:
    return g_settings.vsh_color_animation;
  case OptionId::GlobalThemeAnimationSpeed:
    return g_settings.vsh_color_animation_speed;
  case OptionId::OverlayRefresh: return g_settings.overlay_refresh_seconds;
  case OptionId::OverlayFpsPrecision: return g_settings.overlay_fps_precision;
  case OptionId::OverlayTempUnit: return g_settings.overlay_temp_unit;
  case OptionId::OverlayMemoryUnit: return g_settings.overlay_memory_unit;
  case OptionId::OverlayHorizontal: return g_settings.overlay_horizontal;
  case OptionId::OverlayVertical: return g_settings.overlay_vertical;
  case OptionId::BuzzerVolume: return g_settings.vsh_buzzer_volume;
  case OptionId::PlayerLeds: return s_player_leds;
  case OptionId::LightBrightness: return s_light_brightness;
  case OptionId::PowerIndicatorColor:
    return g_settings.vsh_power_indicator_color;
  case OptionId::FanThreshold: return g_settings.fan_threshold;
  case OptionId::DateTimeSource: return g_settings.datetime_source;
  case OptionId::VibrationStrength:
    return g_settings.controller_vibration_strength;
  case OptionId::MenuFontWeight: return g_settings.vsh_font_weight;
  case OptionId::MenuOpacity: return g_settings.vsh_menu_opacity;
  case OptionId::MenuRailCurve: return g_settings.vsh_rail_curve;
  case OptionId::MenuRailSize: return g_settings.vsh_rail_size;
  case OptionId::MenuParticlesCount: return g_settings.vsh_menu_particles_count;
  case OptionId::MenuParticlesSpeed: return g_settings.vsh_menu_particles_speed;
  case OptionId::MenuParticlesStyle: return g_settings.vsh_menu_particles_style;
  case OptionId::MenuColorAnimation:
    return g_settings.vsh_color_animation;
  case OptionId::MenuColorAnimationSpeed:
    return g_settings.vsh_color_animation_speed;
  case OptionId::ShellBackgroundAnimation:
    return g_settings.shell_background_animation;
  case OptionId::ShellBackgroundAnimationSpeed:
    return g_settings.shell_background_animation_speed;
  case OptionId::ShellBackgroundParticles:
    g_settings.shell_background_particles = static_cast<int>(
        AniketosTheme::NativeShellBackground::ParticleModeFromSetting(
            g_settings.shell_background_particles));
    return g_settings.shell_background_particles;
  case OptionId::ShellTilesOutlineAnimation:
    return g_settings.shell_tiles_outline_animation;
  case OptionId::ShellTilesOutlineAnimationSpeed:
    return g_settings.shell_tiles_outline_animation_speed;
  case OptionId::HomeParticlesCount:
    g_settings.home_particles_count =
        std::clamp(g_settings.home_particles_count, 20, 150);
    return g_settings.home_particles_count;
  case OptionId::HomeParticlesStyle: return g_settings.home_particles_style;
  case OptionId::HomeParticlesHue: return g_settings.home_particles_hue;
  case OptionId::HomeParticlesSpeed: return g_settings.home_particles_speed;
  case OptionId::HomeVideoInterval: return g_settings.home_video_interval;
  case OptionId::HomeImageInterval: return g_settings.home_image_interval;
  case OptionId::HomeVideoVolume: return g_settings.home_video_volume;
  case OptionId::PadSpeakerVolume: return g_settings.pad_speaker_volume;
  case OptionId::HomeBackgroundDim: return g_settings.home_bg_dim;
  case OptionId::HomeBackgroundHaze: return g_settings.home_bg_haze;
  case OptionId::HomeBackgroundVignette: return g_settings.home_bg_vignette;
  case OptionId::HomeBackgroundEdges: return g_settings.home_bg_edges;
  case OptionId::HomePresenceDot: return g_settings.home_presence_dot;
  case OptionId::ShellToggleStyle: return g_settings.shell_toggle_style;
  case OptionId::HenButtonIcon: return g_settings.hen_button_icon;
  case OptionId::ShellClockHourFormat:
    return g_settings.shell_clock_hour_format;
  case OptionId::ShellClockDateOrder:
    return g_settings.shell_clock_date_order;
  case OptionId::ShellClockMonthStyle:
    return g_settings.shell_clock_month_style;
  case OptionId::ShellClockWeekdayStyle:
    return g_settings.shell_clock_weekday_style;
  case OptionId::ShellClockDateSeparator:
    return g_settings.shell_clock_date_separator;
  case OptionId::ShellClockTimeFontSize:
    return g_settings.shell_clock_time_font_size;
  case OptionId::ShellClockDateFontSize:
    return g_settings.shell_clock_date_font_size;
  case OptionId::ShellClockDateSpacing:
    return g_settings.shell_clock_date_spacing;
  case OptionId::ShellUIPanelsAnimation:
    return g_settings.shell_ui_panels_animation;
  case OptionId::ShellUIPanelsAnimationSpeed:
    return g_settings.shell_ui_panels_animation_speed;
  case OptionId::ShellUIPanelsStrength:
    return g_settings.shell_ui_panels_strength;
  case OptionId::ShellUIPanelsOpacity:
    return g_settings.shell_ui_panels_opacity;
  case OptionId::IconColorAnimation:
    return g_settings.system_icon_color_animation;
  case OptionId::IconColorAnimationSpeed:
    return g_settings.system_icon_color_animation_speed;
  case OptionId::ShellGlowIntensity:
    return g_settings.shell_background_glow_intensity;
  case OptionId::ShellTilesCornerRadius:
    return g_settings.shell_tiles_corner_radius;
  default: return g_settings.vsh_color_animation;
  }
}

int selector_index_for(OptionId id) {
  switch (id) {
  case OptionId::MenuAppearanceSelector:
    return std::clamp(g_settings.vsh_menu_appearance, 0, 1);
  case OptionId::HomeVideoFile: return home_video_index();
  case OptionId::CustomFontFile: return custom_font_index();
  case OptionId::HomeImageFile: return home_image_index();
  case OptionId::AccountAvatarFile: return account_avatar_index();
  case OptionId::PerformanceOverlayPosition:
    return g_settings.overlay_pos == 2 ? 1 : 0;
  case OptionId::ControllerAnimationMode:
    return static_cast<int>(controller_get_animation());
  case OptionId::ControllerLedAnimationMode:
    return static_cast<int>(controller_get_player_led_animation());
  case OptionId::VibrationTest: return s_vibration_test;
  case OptionId::HomeBackgroundScope:
    return g_settings.home_background_global ? 1 : 0;
  case OptionId::ShellTilesShape:
    if (!g_settings.shell_tiles_circular)
      return 0;
    return g_settings.shell_tiles_corner_radius >= 100 ? 2 : 1;
  case OptionId::GameIconGame: return static_cast<int>(s_game_icon_game);
  case OptionId::GameIconFile: return static_cast<int>(s_game_icon_file);
  default: return std::max(0, int_target(id));
  }
}

float &float_target(OptionId id) {
  switch (id) {
  case OptionId::OverlayTextSize: return g_settings.overlay_text_size;
  case OptionId::MenuScale: return g_settings.vsh_menu_scale;
  case OptionId::MenuTextSize: return g_settings.vsh_text_size;
  case OptionId::MenuWidth:
  default: return g_settings.vsh_menu_width;
  }
}

float option_slider_number(const Option &option) {
  return option.type == OptionType::SliderInt
             ? static_cast<float>(int_target(option.id))
             : float_target(option.id);
}

float option_slider_step(const Option &option) {
  if (option.type == OptionType::SliderInt)
    return static_cast<float>(std::max(1, option.step_i));
  return option.step_f > 0.0f ? option.step_f : 0.1f;
}
