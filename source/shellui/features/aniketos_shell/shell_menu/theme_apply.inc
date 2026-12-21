void apply_global_animation(int mode, int speed) {
  const int selected_mode = std::clamp(mode, 0, 3);
  const int selected_speed = std::clamp(speed, 25, 400);
  const int animation_mode =
      selected_mode == 1 || selected_mode == 3
          ? static_cast<int>(AniketosTheme::AnimationMode::Rainbow)
          : static_cast<int>(AniketosTheme::AnimationMode::Static);
  g_settings.vsh_color_animation = selected_mode;
  g_settings.vsh_color_animation_speed = selected_speed;
  g_settings.shell_background_animation = animation_mode;
  g_settings.shell_background_animation_speed = selected_speed;
  g_settings.shell_tiles_outline_animation = animation_mode;
  g_settings.shell_tiles_outline_animation_speed = selected_speed;
  g_settings.shell_ui_panels_animation = animation_mode;
  g_settings.shell_ui_panels_animation_speed = selected_speed;
  AniketosTheme::RequestApply();
  ShellClock::RequestRefresh();
  AniketosTheme::IconColor::RequestApply();
}

void apply_global_theme(float r, float g, float b) {
  r = std::clamp(r, 0.0f, 1.0f);
  g = std::clamp(g, 0.0f, 1.0f);
  b = std::clamp(b, 0.0f, 1.0f);
  const bool was_global_theme = g_settings.vsh_global_theme_enabled;
  g_settings.vsh_global_theme_enabled = true;

  if (!was_global_theme) {
    g_settings.vsh_color_animation = 2;
    g_settings.vsh_color_animation_speed = 100;
  }
  g_settings.vsh_left_r = r;
  g_settings.vsh_left_g = g;
  g_settings.vsh_left_b = b;
  g_settings.vsh_right_r = r;
  g_settings.vsh_right_g = g;
  g_settings.vsh_right_b = b;

  const auto base_channel = [](float color) {
    return theme_channel(0.012f + color * 0.055f);
  };
  const int red = theme_channel(r);
  const int green = theme_channel(g);
  const int blue = theme_channel(b);
  g_settings.shell_background_enabled = true;
  g_settings.shell_background_preset =
      static_cast<int>(AniketosTheme::Preset::Custom);
  g_settings.shell_background_base_r = base_channel(r);
  g_settings.shell_background_base_g = base_channel(g);
  g_settings.shell_background_base_b = base_channel(b);
  g_settings.shell_background_glow_r = red;
  g_settings.shell_background_glow_g = green;
  g_settings.shell_background_glow_b = blue;
  g_settings.shell_background_glow_intensity = 100;
  g_settings.shell_background_image_enabled = false;
  g_settings.shell_background_wave_enabled = false;

  g_settings.shell_tiles_outline_enabled = true;
  g_settings.shell_tiles_outline_sync_background = true;
  g_settings.shell_tiles_outline_preset =
      static_cast<int>(AniketosTheme::OutlinePreset::Custom);
  g_settings.shell_tiles_outline_r = red;
  g_settings.shell_tiles_outline_g = green;
  g_settings.shell_tiles_outline_b = blue;

  g_settings.shell_ui_panels_enabled = true;
  g_settings.shell_ui_panels_r = red;
  g_settings.shell_ui_panels_g = green;
  g_settings.shell_ui_panels_b = blue;
  g_settings.shell_ui_panels_strength = 100;

  g_settings.shell_clock_enabled = true;
  g_settings.shell_clock_time_r = red;
  g_settings.shell_clock_time_g = green;
  g_settings.shell_clock_time_b = blue;
  g_settings.shell_clock_date_r = red;
  g_settings.shell_clock_date_g = green;
  g_settings.shell_clock_date_b = blue;

  g_settings.system_icon_color_enabled = true;
  g_settings.system_icon_color_r = red;
  g_settings.system_icon_color_g = green;
  g_settings.system_icon_color_b = blue;

  g_settings.logo_color_enabled = true;
  g_settings.logo_color_r = red;
  g_settings.logo_color_g = green;
  g_settings.logo_color_b = blue;
  HoldAniketosIcon();
  shellui_request_home_reload_after(1500);

  AniketosTheme::NativeShellBackground::DisableImageOverride();
  apply_global_animation(g_settings.vsh_color_animation,
                         g_settings.vsh_color_animation_speed);
}

void reapply_customization() {
  const bool enabled = AniketosTheme::ConfigFromSettings(g_settings).enabled;
  if (enabled)
    AniketosTheme::RequestApply();
  else
    AniketosTheme::RequestRestore();
  ShellClock::RequestRefresh();
  HomeVideo::Restart();
  HomeVideo::RestartImage();
  shellui_request_home_reload();
  shellui_request_presence_reload(1500, false);
}
