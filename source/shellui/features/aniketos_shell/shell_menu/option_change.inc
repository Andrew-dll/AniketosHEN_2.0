void leave_global_theme(OptionId id) {
  if (g_settings.vsh_global_theme_enabled && is_global_theme_owned_option(id)) {
    g_settings.vsh_global_theme_enabled = false;
    AniketosTheme::RequestApply();
    AniketosTheme::IconColor::RequestApply();
    ShellClock::RequestRefresh();
    notify("notify.vsh.global_theme.off");
  }
}

void write_color(OptionId id, const AniketosTheme::RGB &rgb) {
  const int red = theme_channel(rgb.r);
  const int green = theme_channel(rgb.g);
  const int blue = theme_channel(rgb.b);
  const auto assign_channels = [&](int &out_red, int &out_green,
                                   int &out_blue) {
    out_red = red;
    out_green = green;
    out_blue = blue;
  };
  switch (id) {
  case OptionId::ColorGlobal:
    apply_global_theme(rgb.r, rgb.g, rgb.b);
    break;
  case OptionId::ColorMenuRight:
    g_settings.vsh_right_r = rgb.r;
    g_settings.vsh_right_g = rgb.g;
    g_settings.vsh_right_b = rgb.b;
    break;
  case OptionId::ColorController: {
    g_settings.controller_lightbar_custom = true;
    controller_set_custom_channel(false, 0, static_cast<uint8_t>(red));
    controller_set_custom_channel(false, 1, static_cast<uint8_t>(green));
    controller_set_custom_channel(false, 2, static_cast<uint8_t>(blue));
    if (controller_get_animation() == ControllerAnimation::Off)
      (void)controller_apply_custom_color(false);
    else
      controller_start_animation(controller_get_animation());
    break;
  }
  case OptionId::ColorController2: {
    controller_set_custom_channel(true, 0, static_cast<uint8_t>(red));
    controller_set_custom_channel(true, 1, static_cast<uint8_t>(green));
    controller_set_custom_channel(true, 2, static_cast<uint8_t>(blue));
    if (controller_get_animation() == ControllerAnimation::Pulse) {
      controller_start_animation(ControllerAnimation::Pulse);
    } else {
      controller_stop_animation();
      (void)controller_apply_custom_color(true);
    }
    break;
  }
  case OptionId::ColorBackground:
    assign_channels(g_settings.shell_background_base_r,
                    g_settings.shell_background_base_g,
                    g_settings.shell_background_base_b);
    break;
  case OptionId::ColorGlow:
    assign_channels(g_settings.shell_background_glow_r,
                    g_settings.shell_background_glow_g,
                    g_settings.shell_background_glow_b);
    break;
  case OptionId::ColorOutline:
    assign_channels(g_settings.shell_tiles_outline_r,
                    g_settings.shell_tiles_outline_g,
                    g_settings.shell_tiles_outline_b);
    break;
  case OptionId::ColorPanels:
    assign_channels(g_settings.shell_ui_panels_r, g_settings.shell_ui_panels_g,
                    g_settings.shell_ui_panels_b);
    break;
  case OptionId::ColorClockTime:
    assign_channels(g_settings.shell_clock_time_r, g_settings.shell_clock_time_g,
                    g_settings.shell_clock_time_b);
    break;
  case OptionId::ColorClockDate:
    assign_channels(g_settings.shell_clock_date_r, g_settings.shell_clock_date_g,
                    g_settings.shell_clock_date_b);
    break;
  case OptionId::ColorIcon:
    assign_channels(g_settings.system_icon_color_r,
                    g_settings.system_icon_color_g,
                    g_settings.system_icon_color_b);
    break;
  case OptionId::ColorLogo:
    assign_channels(g_settings.logo_color_r, g_settings.logo_color_g,
                    g_settings.logo_color_b);
    if (g_settings.logo_color_enabled) {
      HoldAniketosIcon();
      shellui_request_home_reload_after(1500);
    }
    break;
  default:
    break;
  }
}

void write_slider_color(OptionId id, int position) {
  write_color(id, color_with(color_of(id), color_mode(id), position));
}

const std::string *step_file(const std::vector<std::string> &files, int index,
                             int direction, const std::string &current) {
  if (files.empty())
    return nullptr;
  const int next =
      std::clamp(index + direction, 0, static_cast<int>(files.size()) - 1);
  const std::string &file = files[static_cast<size_t>(next)];
  return file == current ? nullptr : &file;
}

bool step_home_image(int direction) {
  const std::string *chosen = step_file(HomeVideo::Images(), home_image_index(),
                                        direction, g_settings.home_image_path);
  if (!chosen)
    return false;
  g_settings.home_image_path = *chosen;
  HomeVideo::RestartImage();
  return true;
}

bool step_account_avatar(int direction) {
  const std::string *chosen =
      step_file(AccountAvatar::Files(), account_avatar_index(), direction,
                g_settings.account_avatar_path);
  if (!chosen)
    return false;
  g_settings.account_avatar_path = *chosen;
  g_settings.account_avatar_user = AccountAvatar::SignedInUser();
  s_deferred_avatar_refresh = true;
  return true;
}

bool step_custom_font(int direction) {
  const std::vector<std::string> &files =
      AniketosTheme::CustomFont::Files(true);
  const std::string *chosen = step_file(files, custom_font_index(), direction,
                                        g_settings.custom_font_path);
  if (!chosen)
    return false;
  g_settings.custom_font_path = *chosen;
  return true;
}

bool step_home_video(int direction) {
  const std::string *chosen = step_file(HomeVideo::Videos(), home_video_index(),
                                        direction, g_settings.home_video_path);
  if (!chosen)
    return false;
  g_settings.home_video_path = *chosen;
  HomeVideo::Restart();
  return true;
}

bool change_standalone_option(const Option &option, int direction) {
  bool changed = true;
  switch (option.id) {
  case OptionId::MenuAppearanceSelector:
    g_settings.vsh_menu_appearance =
        std::clamp(g_settings.vsh_menu_appearance, 0, 1) == 0 ? 1 : 0;
    break;
  case OptionId::GlobalThemeAnimation:
    apply_global_animation(g_settings.vsh_color_animation + direction,
                           g_settings.vsh_color_animation_speed);
    break;
  case OptionId::GlobalThemeAnimationSpeed:
    apply_global_animation(g_settings.vsh_color_animation,
                           g_settings.vsh_color_animation_speed +
                               direction * option.step_i);
    break;
  case OptionId::MenuRailPosition: {
    const int current = g_settings.vsh_rail_position;
    int next = current;
    if (current >= 0 && current < 4) {
      next = std::clamp(current + direction, 0, 3);
    } else if (direction > 0) {
      next = 0;
    } else if (direction < 0) {
      const int steps = (-direction) % 4;
      next = steps == 0 ? 0 : 4 - steps;
    }
    changed = next != current;
    set_rail_position(next);
    s_rail_moving = false;
    break;
  }
  case OptionId::PerformanceOverlayPosition: {
    const int previous = g_settings.overlay_pos;
    const int position =
        std::clamp(selector_index_for(option.id) + direction, 0, 1);
    g_settings.overlay_pos = position == 1 ? 2 : 0;
    changed = g_settings.overlay_pos != previous;
    s_overlay_dirty = true;
    break;
  }
  case OptionId::HomeImageFile:
    changed = step_home_image(direction);
    break;
  case OptionId::AccountAvatarFile:
    changed = step_account_avatar(direction);
    break;
  case OptionId::CustomFontFile:
    changed = step_custom_font(direction);
    break;
  case OptionId::HomeVideoFile:
    changed = step_home_video(direction);
    break;
  case OptionId::ControllerAnimationMode: {
    const int current = selector_index_for(option.id);
    const int next =
        std::clamp(current + direction, 0, option.string_count - 1);
    changed = next != current;
    if (changed) {
      if (next == 0) {
        controller_stop_animation();
        if (g_settings.controller_lightbar_custom) {
          g_settings.controller_lightbar_custom = false;
          request_save();
        }
      } else {
        controller_start_animation(static_cast<ControllerAnimation>(next));
      }
    }
    break;
  }
  case OptionId::ControllerLedAnimationMode: {
    const int current = selector_index_for(option.id);
    const int next =
        std::clamp(current + direction, 0, option.string_count - 1);
    changed = next != current;
    if (changed) {
      if (next == 0) {
        controller_start_player_led_animation(PlayerLedAnimation::Off);
        (void)controller_set_player_leds(s_player_leds + 1);
      } else {
        controller_start_player_led_animation(
            static_cast<PlayerLedAnimation>(next));
      }
    }
    break;
  }
  case OptionId::VibrationTest: {
    const int current = selector_index_for(option.id);
    const int next =
        std::clamp(current + direction, 0, option.string_count - 1);
    changed = next != current;
    s_vibration_test = next;
    if (changed) {
      constexpr VibrationPattern patterns[] = {
          VibrationPattern::Short, VibrationPattern::Long,
          VibrationPattern::Heartbeat, VibrationPattern::Light,
          VibrationPattern::Heavy, VibrationPattern::Wave};
      if (!controller_vibrate(patterns[next]))
        notify("notify.controller.vibration_failed");
    }
    break;
  }
  case OptionId::HomeBackgroundScope: {
    const int current = selector_index_for(option.id);
    const int next = std::clamp(current + direction, 0, 1);
    changed = next != current;
    g_settings.home_background_global = next != 0;
    break;
  }
  case OptionId::ShellTilesShape: {
    const int current = selector_index_for(option.id);
    const int next = std::clamp(current + direction, 0, 2);
    changed = next != current;
    if (changed) {
      if (next == 0) {
        g_settings.shell_tiles_circular = false;
      } else if (next == 2) {
        g_settings.shell_tiles_circular = true;
        g_settings.shell_tiles_corner_radius = 100;
      } else {
        g_settings.shell_tiles_circular = true;
        if (g_settings.shell_tiles_corner_radius == 0 ||
            g_settings.shell_tiles_corner_radius >= 100)
          g_settings.shell_tiles_corner_radius = 45;
      }
      shellui_request_home_reload_after(400);
    }
    break;
  }
  case OptionId::GameIconGame: {
    const std::vector<GameIcons::GameEntry> games = GameIcons::Games(false);
    if (games.empty())
      return true;
    const int current = static_cast<int>(
        std::min(s_game_icon_game, games.size() - 1));
    const int next = std::clamp(current + direction, 0,
                                static_cast<int>(games.size()) - 1);
    changed = next != current;
    s_game_icon_game = static_cast<size_t>(next);
    if (changed) {
      const std::vector<GameIcons::IconFile> files =
          GameIcons::IconFiles(false);
      for (size_t i = 0; i < files.size(); ++i) {
        if (files[i].path == games[static_cast<size_t>(next)].icon) {
          s_game_icon_file = i;
          break;
        }
      }
    }
    break;
  }
  case OptionId::GameIconFile: {
    const std::vector<GameIcons::IconFile> files = GameIcons::IconFiles(false);
    const std::vector<GameIcons::GameEntry> games = GameIcons::Games(false);
    if (files.empty() || games.empty())
      return true;
    const int current = static_cast<int>(
        std::min(s_game_icon_file, files.size() - 1));
    const int next = std::clamp(current + direction, 0,
                                static_cast<int>(files.size()) - 1);
    changed = next != current;
    s_game_icon_file = static_cast<size_t>(next);
    if (changed) {
      const GameIcons::GameEntry &game =
          games[std::min(s_game_icon_game, games.size() - 1)];
      if (GameIcons::SetGameIcon(game.id,
                                 files[static_cast<size_t>(next)].name))
        shellui_request_home_reload_after(600);
    }
    break;
  }
  default:
    return false;
  }
  if (changed && option.id != OptionId::ControllerAnimationMode &&
      option.id != OptionId::ControllerLedAnimationMode &&
      option.id != OptionId::VibrationTest &&
      option.id != OptionId::GameIconGame &&
      option.id != OptionId::GameIconFile)
    request_save();
  return true;
}

void change_int_slider(const Option &option, int direction) {
  int &target = int_target(option.id);
  const int previous = target;
  if (option.id == OptionId::MenuParticlesCount)
    target = std::clamp((target + 5) / 10 * 10, 10, 100);
  target = std::clamp(target + direction * option.step_i, option.minimum_i,
                      option.maximum_i);
  switch (option.id) {
  case OptionId::FanThreshold:
    if (g_settings.enable_fan_speed &&
        !AniketosFan::SetTarget(g_settings.fan_threshold))
      notify("notify.fan.adjust_failed");
    break;
  case OptionId::ShellTilesCornerRadius:
    if (target != previous || !g_settings.shell_tiles_circular) {
      g_settings.shell_tiles_circular = true;
      shellui_request_home_reload_after(400);
    }
    break;
  case OptionId::HomeVideoVolume:
    if (target > previous)
      g_settings.home_video_sound = true;
    break;
  default:
    break;
  }
}

void change_list_option(const Option &option, int direction) {
  int &target = int_target(option.id);
  const int previous = target;
  target = std::clamp(target + direction, 0, option.string_count - 1);
  switch (option.id) {
  case OptionId::PlayerLeds:
    if (!controller_set_player_leds(target + 1))
      notify("notify.controller.leds_failed");
    break;
  case OptionId::LightBrightness:
    if (!controller_set_light_brightness(target))
      notify("notify.controller.leds_failed");
    break;
  case OptionId::BuzzerVolume:
    (void)Buzzer::SetVolumeAndConfirm(static_cast<Buzzer::Volume>(target));
    break;
  case OptionId::PowerIndicatorColor:
    (void)PowerIndicator::SetColor(static_cast<PowerIndicator::Color>(target));
    break;
  case OptionId::MenuPosition:
    if (target != previous)
      g_settings.vsh_menu_x = menu_position_x(target);
    break;
  case OptionId::HenButtonIcon:
    if (target != previous)
      shellui_request_home_reload_after(1500);
    break;
  default:
    break;
  }
}

void finish_change(OptionId id) {
  if (is_shell_background_option(id)) {
    g_settings.shell_background_enabled = true;
    g_settings.shell_background_preset =
        static_cast<int>(AniketosTheme::Preset::Custom);
    if (g_settings.shell_background_enabled)
      AniketosTheme::RequestApply();
    else
      AniketosTheme::RequestRestore();
  }
  if (is_shell_tile_option(id)) {
    g_settings.shell_tiles_outline_enabled = true;
    g_settings.shell_tiles_outline_sync_background = false;
    g_settings.shell_tiles_outline_preset =
        static_cast<int>(AniketosTheme::OutlinePreset::Custom);
  }
  if (is_shell_clock_option(id))
    ShellClock::RequestRefresh();
  if (is_shell_ui_panel_option(id))
    g_settings.shell_ui_panels_enabled = true;
  if (is_icon_color_option(id))
    AniketosTheme::IconColor::RequestApply();
  leave_global_theme(id);
  Telemetry::SetRefreshSeconds(g_settings.overlay_refresh_seconds);
  if (is_overlay_option(id))
    s_overlay_dirty = true;
  request_save();
}

void change_option(const Option &option, int direction) {
  if (change_standalone_option(option, direction))
    return;
  switch (option.type) {
  case OptionType::ColorSlider:
    write_slider_color(option.id,
                       std::clamp(std::atoi(option.value.c_str()) + direction,
                                  0, option.maximum_i));
    break;
  case OptionType::SliderInt:
    change_int_slider(option, direction);
    break;
  case OptionType::SliderFloat: {
    float &target = float_target(option.id);
    target = std::clamp(target + direction * option.step_f, option.minimum_f,
                        option.maximum_f);
    break;
  }
  case OptionType::Strings:
    change_list_option(option, direction);
    break;
  default:
    break;
  }
  finish_change(option.id);
}
