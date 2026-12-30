void hidden_apps_page(std::vector<Option> &options) {
  const std::vector<HiddenApps::Entry> hidden = HiddenApps::List();
  options.push_back(toggle(tr("vsh.hidden.enable"), OptionId::HomeHideApps,
                           g_settings.home_hide_apps));
  for (const HiddenApps::Entry &entry : hidden) {
    Option row = action(
        TitleInfo::WithName("vsh.hidden.show_fmt", entry.name).c_str(),
        OptionId::HiddenAppShow);
    row.external_key = entry.title_id;
    options.push_back(row);
  }
  if (hidden.size() > 1)
    options.push_back(
        action(tr("vsh.hidden.show_all"), OptionId::HiddenAppsShowAll));
  options.push_back(value(hidden.empty() ? tr("vsh.hidden.none")
                                         : tr("vsh.hidden.hint"),
                          ""));
}

void system_tiles_page(std::vector<Option> &options) {
  options = {
      toggle("PlayStation Plus", OptionId::HomeTilePsPlus, g_settings.home_tile_ps_plus),
      toggle("PlayStation Store", OptionId::HomeTilePsStore, g_settings.home_tile_ps_store),
      toggle("Discover", OptionId::HomeTileDiscover, g_settings.home_tile_discover),
      toggle("All Apps", OptionId::HomeTileAllApps, g_settings.home_tile_all_apps),
      toggle("Welcome", OptionId::HomeTileWelcome, g_settings.home_tile_welcome),
      toggle("Live TV on PS5", OptionId::HomeTileLiveTv, g_settings.home_tile_live_tv),
      value(tr("vsh.system_tiles.hint"), ""),
  };
}

void information_page(std::vector<Option> &options) {
  const Telemetry::Snapshot telemetry = Telemetry::GetSnapshot();
  const auto reading = [&options](const char *title, std::string text) {
    options.push_back(value(title, std::move(text)));
  };
  const auto identifier = [&options](const char *name, const std::string &hex,
                                     size_t keep) {
    if (hex.size() != 32)
      return;
    std::string digits = hex;
    if (!s_show_serial)
      for (size_t at = keep * 2; at < digits.size(); ++at)
        digits[at] = '*';
    Option row = value(name, digits);
    row.wide_value = true;
    options.push_back(row);
  };

  if (telemetry.system_name_valid && !s_remote_view)
    reading(tr("vsh.info.system_name"), telemetry.system_name);
  if (telemetry.model_valid)
    reading(tr("vsh.info.model"), telemetry.model);
  if (telemetry.serial_valid)
    reading(tr("vsh.info.serial"),
            s_show_serial ? telemetry.serial : masked_serial(telemetry.serial));
  identifier(tr("vsh.info.idps"), telemetry.idps, 4);
  identifier(tr("vsh.info.open_psid"), telemetry.open_psid, 0);
  reading(tr("vsh.info.firmware"), telemetry.firmware.empty()
                                       ? tr("vsh.info.unavailable")
                                       : telemetry.firmware);
  if (!telemetry.kernel_build.empty())
    reading(tr("vsh.info.kernel"), short_kernel_build(telemetry.kernel_build));
  if (!telemetry.soc.empty())
    reading(tr("vsh.info.soc"), telemetry.soc);
  if (telemetry.cpu_threads > 0)
    reading(tr("vsh.info.cpu_threads"), std::to_string(telemetry.cpu_threads));
  if (telemetry.cpu_frequency_valid)
    reading(tr("vsh.info.cpu_frequency"),
            std::to_string(telemetry.cpu_frequency_hz / 1000000u) + " MHz");
  if (telemetry.base_clock_hz > 0)
    reading(tr("vsh.info.base_clock"),
            number(static_cast<float>(telemetry.base_clock_hz) / 1e6f, 1) +
                " MHz");
  reading(tr("vsh.info.disc_drive"), telemetry.disc_drive
                                         ? tr("vsh.info.detected")
                                         : tr("vsh.info.not_detected"));
  if (telemetry.memory_valid) {
    reading(tr("vsh.info.system_memory"),
            std::to_string(telemetry.memory_used_mb) + " / " +
                std::to_string(telemetry.memory_total_mb) + " MB");
    reading(tr("vsh.info.free_memory"),
            std::to_string(telemetry.memory_free_mb) + " MB");
  }
  if (telemetry.swap_bytes > 0)
    reading(tr("vsh.info.swap"),
            number(static_cast<float>(telemetry.swap_bytes) /
                       (1024.0f * 1024.0f * 1024.0f),
                   1) +
                " GB");
  if (telemetry.storage_valid)
    reading(tr("vsh.info.storage"),
            storage_amount(telemetry.storage_free_bytes,
                           telemetry.storage_total_bytes) +
                " (" +
                number(100.0f - telemetry.storage_used_percent, 1) + "%)");
  if (telemetry.uptime_valid)
    reading(tr("vsh.info.uptime"), uptime_text(telemetry.uptime_seconds));
  if (telemetry.local_ip_valid)
    reading(tr("vsh.info.local_ip"), telemetry.local_ip);
  if (telemetry.serial_valid)
    options.push_back(action(s_show_serial ? tr("vsh.info.hide_serial")
                                           : tr("vsh.info.show_serial"),
                             OptionId::RevealSerialNumber));
}

void fan_page(std::vector<Option> &options) {
  const Telemetry::Snapshot telemetry = Telemetry::GetSnapshot();
  options = {
      toggle(tr("vsh.m.fan_manual"), OptionId::FanDynamic,
             g_settings.enable_fan_speed),
      slider_int(tr("vsh.m.fan_threshold"), OptionId::FanThreshold,
                 std::clamp(g_settings.fan_threshold,
                            aniketos::kFanThresholdMinCelsius,
                            aniketos::kFanThresholdMaxCelsius),
                 aniketos::kFanThresholdMinCelsius,
                 aniketos::kFanThresholdMaxCelsius, 1),
  };
  if (telemetry.cpu_temperature_valid)
    options.push_back(value(tr("vsh.info.cpu_temp"),
                            std::to_string(telemetry.cpu_temperature_c) +
                                kCelsiusSuffix));
  if (telemetry.soc_temperature_valid)
    options.push_back(value(tr("vsh.info.soc_temp"),
                            std::to_string(telemetry.soc_temperature_c) +
                                kCelsiusSuffix));
  if (telemetry.fan_duty_valid)
    options.push_back(value(tr("vsh.m.fan_speed"),
                            number(telemetry.fan_duty_percent, 1) + "%"));
}

void console_pages(Page page, std::vector<Option> &options) {
  switch (page) {
  case Page::ConsoleManagement:
    options = {submenu(Page::Information), submenu(Page::DateTime),
               submenu(Page::DiscPlayer), submenu(Page::HiddenApps),
               submenu(Page::SystemTiles),
               submenu(Page::Power), submenu(Page::Fan),
               submenu(Page::Services)};
    break;
  case Page::Services:
    options = {
        toggle(tr_or("vsh.services.ftp", "FTP Server"), OptionId::ServiceFtp,
               g_settings.services_ftpsrv),
        toggle(tr_or("vsh.services.klog", "Klog Server"),
               OptionId::ServiceKlog, g_settings.services_klogsrv),
        toggle(tr_or("vsh.services.web", "Web Server"), OptionId::ServiceWeb,
               g_settings.services_websrv),
        toggle(tr_or("vsh.services.shell", "Shell Server"), OptionId::ServiceSh,
               g_settings.services_shsrv),
        toggle(tr_or("vsh.services.gdb", "Debug Server"), OptionId::ServiceGdb,
               g_settings.services_gdbsrv),
        toggle(tr_or("vsh.services.rpc", "Discord RPC Server"),
               OptionId::ServiceRpc, g_settings.services_rpcsrv),
        separator(),
        toggle(tr_or("vsh.services.mounts", "Mount USB and External Drives"),
               OptionId::MountExternalDrives, g_settings.mounts_external),
    };
    break;
  case Page::DateTime: {
    const char *sources[] = {
        tr_or("vsh.datetime.source.network", "Network"),
        tr_or("vsh.datetime.source.fake", "Fake Date")};
    options = {
        action(tr_or("vsh.datetime.update", "Update Date and Time"),
               OptionId::DateTimeUpdate),
        choice(tr_or("vsh.datetime.source", "Source"),
               OptionId::DateTimeSource, sources, g_settings.datetime_source),
        toggle(tr_or("vsh.datetime.auto", "Update at Startup"),
               OptionId::DateTimeAuto, g_settings.datetime_auto),
    };
    break;
  }
  case Page::DiscPlayer:
    options = {
        toggle(tr_or("vsh.disc.close_player", "Close Disc Player on Load"),
               OptionId::DiscClosePlayer, g_settings.disc_close_player),
        toggle(tr_or("vsh.disc.eject", "Eject Disc on Load"),
               OptionId::DiscEject, g_settings.disc_eject),
    };
    break;
  case Page::HiddenApps:
    hidden_apps_page(options);
    break;
  case Page::SystemTiles:
    system_tiles_page(options);
    break;
  case Page::Information:
    information_page(options);
    break;
  case Page::Power:
    options = {
        action(tr("vsh.m.rest_mode"), OptionId::RestMode),
        action(tr("vsh.power.reboot_console"), OptionId::RebootConsole),
        action(tr("vsh.power.power_off"), OptionId::PowerOff),
        submenu(Page::PowerIndicator),
        submenu(Page::Buzzer),
    };
    break;
  case Page::Fan:
    fan_page(options);
    break;
  case Page::PowerIndicator: {
    const char *colors[] = {tr("vsh.indicator.white"),
                            tr("vsh.indicator.blue"),
                            tr("vsh.indicator.orange")};
    options = {choice(tr("vsh.indicator.color"), OptionId::PowerIndicatorColor,
                      colors, g_settings.vsh_power_indicator_color)};
    break;
  }
  case Page::Buzzer: {
    const char *volumes[] = {tr("vsh.buzzer.volume_high"),
                             tr("vsh.buzzer.volume_medium"),
                             tr("vsh.buzzer.volume_low")};
    options = {
        choice(tr("vsh.buzzer.volume"), OptionId::BuzzerVolume, volumes,
               g_settings.vsh_buzzer_volume),
        action(tr("vsh.debug.buzzer.short"), OptionId::BuzzerShort),
        action(tr("vsh.debug.buzzer.long"), OptionId::BuzzerLong),
        action(tr("vsh.debug.buzzer.error"), OptionId::BuzzerError),
    };
    break;
  }
  default:
    break;
  }
}

void controller_pages(Page page, std::vector<Option> &options) {
  switch (page) {
  case Page::Controller:
    options = {
        submenu(Page::ControllerLightBar),
        submenu(Page::ControllerLeds),
        submenu(Page::ControllerVibration),
        submenu(Page::ControllerSpeaker),
        submenu(Page::ControllerDs4),
        action(tr("controller.restore"), OptionId::ControllerRestore),
    };
    break;
  case Page::ControllerLightBar: {
    const char *levels[] = {tr("controller.leds.bright"),
                            tr("controller.leds.medium"),
                            tr("controller.leds.dim")};
    const char *animations[] = {
        tr("vsh.common.off"),
        tr("controller.animation.breathe"),
        tr("controller.animation.pulse"),
        tr("controller.animation.rainbow"),
        tr("controller.animation.spectrum"),
        tr("controller.animation.neon"),
    };
    const ControllerAnimation animation = controller_get_animation();
    options = {
        color_slider(tr("controller.lightbar.primary"), OptionId::ColorController),
    };
    if (animation == ControllerAnimation::Pulse)
      options.push_back(color_slider(tr("vsh.m.lightbar_color2"),
                                     OptionId::ColorController2));
    options.push_back(choice(tr("controller.leds.brightness"),
                             OptionId::LightBrightness, levels,
                             s_light_brightness));
    options.push_back(choice(tr("controller.animation"),
                             OptionId::ControllerAnimationMode, animations,
                             static_cast<int>(animation)));
    options.push_back(action(tr("controller.animation.stop"),
                             OptionId::ControllerAnimationStop));
    break;
  }
  case Page::ControllerLeds: {
    const char *players[] = {"1", "2", "3", "4"};
    const char *animations[] = {
        tr("vsh.common.off"),
        tr("controller.leds.chase"),
        tr("controller.leds.countdown"),
        tr("controller.leds.blink"),
    };
    const int animation = static_cast<int>(controller_get_player_led_animation());
    options = {
        choice(tr("vsh.m.player_number"), OptionId::PlayerLeds, players,
               s_player_leds),
        choice(tr("controller.leds.animation"),
               OptionId::ControllerLedAnimationMode, animations, animation),
        action(tr("controller.leds.restore"), OptionId::LedRestore),
    };
    break;
  }
  case Page::ControllerVibration: {
    const char *tests[] = {
        tr("controller.vibration.short"),
        tr("controller.vibration.long"),
        tr("controller.vibration.heartbeat"),
        tr("controller.vibration.light"),
        tr("controller.vibration.heavy"),
        tr("controller.vibration.wave"),
    };
    options = {
        slider_int(tr("controller.vibration.strength"),
                   OptionId::VibrationStrength,
                   g_settings.controller_vibration_strength, 10, 100, 10),
        choice(tr("controller.vibration.test"), OptionId::VibrationTest,
               tests, s_vibration_test),
        action(tr("controller.vibration.stop"), OptionId::VibrationStop),
    };
    break;
  }
  case Page::ControllerSpeaker:
    options = {
        toggle(tr("controller.pad_speaker_mirror"), OptionId::PadSpeakerMirror,
               g_settings.pad_speaker_mirror),
    };
    if (g_settings.pad_speaker_mirror)
      options.push_back(slider_int(tr("controller.pad_speaker_volume"),
                                   OptionId::PadSpeakerVolume,
                                   g_settings.pad_speaker_volume, 0, 100, 5));
    break;
  case Page::ControllerDs4:
    options = {
        toggle(tr("controller.ds4_ps5_games"), OptionId::Ds4InPs5Games,
               g_settings.ds4_in_ps5_games),
        value(tr("controller.ds4_ps5_games.hint"), ""),
    };
    break;
  default:
    break;
  }
}

void home_pages(Page page, std::vector<Option> &options) {
  switch (page) {
  case Page::HomeScreen:
    options = {submenu(Page::HomeBackground), submenu(Page::ShellClock),
               submenu(Page::HomeTabs), submenu(Page::ShellTiles),
               submenu(Page::Folders), submenu(Page::HomeProfile)};
    break;
  case Page::Folders: {
    const std::vector<FolderSummary> folders = folder_list();
    for (size_t i = 0; i < folders.size(); ++i) {
      Option row =
          option_row(folders[i].name.c_str(), OptionType::Submenu,
                     OptionId::FolderOpen);
      row.target = Page::FolderDetail;
      row.payload = static_cast<uint64_t>(i);
      options.push_back(row);
    }
    if (folders.empty())
      options.push_back(value(tr("vsh.folders.none"), ""));
    options.push_back(separator());
    if (folders.size() < 16)
      options.push_back(action(tr("vsh.folders.new"), OptionId::FolderNew));
    else
      options.push_back(value(tr("vsh.folders.full"), ""));
    break;
  }
  case Page::FolderDetail: {
    const std::vector<FolderSummary> folders = folder_list();
    if (s_folder_detail_index < 0 ||
        static_cast<size_t>(s_folder_detail_index) >= folders.size()) {
      options = {value(tr("vsh.folders.none"), "")};
      break;
    }
    const size_t index = static_cast<size_t>(s_folder_detail_index);
    const FolderSummary &folder = folders[index];
    const auto add = [&options](const char *title, OptionId id,
                                uint64_t payload) {
      Option row = action(title, id);
      row.payload = payload;
      options.push_back(row);
    };
    add(tr("vsh.folders.rename"), OptionId::FolderRename, index);
    add(tr("vsh.folders.delete"), OptionId::FolderDelete, index);
    if (index > 0)
      add(tr("vsh.folders.move_up"), OptionId::FolderMoveUp, index);
    if (index + 1 < folders.size())
      add(tr("vsh.folders.move_down"), OptionId::FolderMoveDown, index);
    options.push_back(separator());
    if (folder.titles.size() < 64)
      add(tr("vsh.folders.add_games"), OptionId::FolderAddGames, index);
    else
      options.push_back(value(tr("vsh.folders.folder_full"), ""));
    if (folder.titles.empty())
      options.push_back(value(tr("vsh.folders.empty"), ""));
    for (size_t i = 0; i < folder.titles.size(); ++i) {
      const std::string &title = folder.titles[i];
      std::string name = AniketosShell::TitleInfo::ReadName(title);
      if (name.empty())
        name = title;
      Option row =
          option_row(name.c_str(), OptionType::Submenu, OptionId::FolderGameOpen);
      row.target = Page::FolderGame;
      row.payload = static_cast<uint64_t>(i);
      row.external_key = title;
      options.push_back(row);
    }
    break;
  }
  case Page::FolderGame: {
    const std::vector<FolderSummary> folders = folder_list();
    if (s_folder_detail_index < 0 ||
        static_cast<size_t>(s_folder_detail_index) >= folders.size()) {
      options = {value(tr("vsh.folders.none"), "")};
      break;
    }
    const std::vector<std::string> &titles =
        folders[static_cast<size_t>(s_folder_detail_index)].titles;
    if (s_folder_game_index < 0 ||
        static_cast<size_t>(s_folder_game_index) >= titles.size()) {
      options = {value(tr("vsh.folders.empty"), "")};
      break;
    }
    if (s_folder_game_index > 0) {
      Option row = action(tr("vsh.folders.game_up"), OptionId::FolderGameMoveUp);
      row.payload = static_cast<uint64_t>(s_folder_game_index);
      options.push_back(row);
    }
    if (static_cast<size_t>(s_folder_game_index + 1) < titles.size()) {
      Option row =
          action(tr("vsh.folders.game_down"), OptionId::FolderGameMoveDown);
      row.payload = static_cast<uint64_t>(s_folder_game_index);
      options.push_back(row);
    }
    if (!options.empty())
      options.push_back(separator());
    Option remove =
        action(tr("vsh.folders.remove_game"), OptionId::FolderRemoveTitle);
    remove.payload = static_cast<uint64_t>(s_folder_game_index);
    options.push_back(remove);
    break;
  }
  case Page::FolderAddGame: {
    const std::vector<FolderSummary> folders = folder_list();
    if (s_folder_detail_index < 0 ||
        static_cast<size_t>(s_folder_detail_index) >= folders.size()) {
      options = {value(tr("vsh.folders.none"), "")};
      break;
    }
    const size_t folder_index = static_cast<size_t>(s_folder_detail_index);
    const std::vector<std::string> &titles = folders[folder_index].titles;
    if (titles.size() >= 64) {
      options = {value(tr("vsh.folders.folder_full"), "")};
      break;
    }
    const std::string folder_space = folders[folder_index].space;
    for (const GameIcons::GameEntry &game : GameIcons::Games(false)) {
      if (!titles.empty() && folder_title_space(game.id) != folder_space)
        continue;
      if (std::find(titles.begin(), titles.end(), game.id) != titles.end())
        continue;
      Option row = action(game.name.c_str(), OptionId::FolderAddTitle);
      row.payload = static_cast<uint64_t>(s_folder_detail_index);
      row.external_key = game.id;
      options.push_back(row);
    }
    if (options.empty())
      options.push_back(value(tr("vsh.folders.no_games"), ""));
    break;
  }
  case Page::HomeBackground: {
    const char *scope[] = {tr("vsh.home_bg.home_only"),
                           tr("vsh.home_bg.system_screens")};
    const bool has_media =
        (g_settings.home_video_enabled && !HomeVideo::Videos().empty()) ||
        (g_settings.home_image_enabled && !HomeVideo::Images().empty());
    options = {submenu(Page::HomeBgVideo), submenu(Page::HomeBgImage)};
    if (has_media)
      options.push_back(submenu(Page::HomeBgEffects));
    options.push_back(submenu(Page::HomeParticles));
    options.push_back(choice(tr("vsh.home_bg.where"),
                             OptionId::HomeBackgroundScope, scope,
                             g_settings.home_background_global ? 1 : 0));
    if (has_media)
      options.push_back(toggle(tr("vsh.home_bg.fade"),
                               OptionId::HomeBackgroundFade,
                               g_settings.home_background_fade));
    break;
  }
  case Page::HomeBgVideo: {
    options = {toggle(tr("vsh.home_video.enable"), OptionId::HomeVideoEnabled,
                      g_settings.home_video_enabled)};
    if (g_settings.home_video_enabled) {
      const std::vector<std::string> &videos = HomeVideo::Videos();
      const bool empty = videos.empty();
      options.push_back(toggle(tr("vsh.home_video.random"),
                               OptionId::HomeVideoRandom,
                               g_settings.home_video_random));
      if (g_settings.home_video_random) {
        options.push_back(value(
            tr("vsh.home_video.source"),
            tr(empty ? "vsh.home_video.no_videos"
                     : "vsh.home_video.random_folder")));
        options.push_back(slider_int(
            tr("vsh.home_video.interval"), OptionId::HomeVideoInterval,
            std::clamp(g_settings.home_video_interval, 5, 600), 5, 600, 5));
      } else if (!empty) {
        options.push_back(file_choice(tr("vsh.home_video.file"),
                                      OptionId::HomeVideoFile, videos,
                                      g_settings.home_video_path,
                                      tr("vsh.home_video.no_videos")));
      }
      options.push_back(toggle(tr("vsh.home_video.sound"),
                               OptionId::HomeVideoSound,
                               g_settings.home_video_sound));
      if (g_settings.home_video_sound)
        options.push_back(slider_int(tr("vsh.home_video.volume"),
                                     OptionId::HomeVideoVolume,
                                     g_settings.home_video_volume, 0, 100, 5));
      options.push_back(
          action(tr("vsh.home_video.refresh"), OptionId::HomeVideoRefresh));
      if (empty)
        options.push_back(value(tr("vsh.home_video.file"),
                                tr("vsh.home_video.no_videos")));
      options.push_back(import_files(ANIKETOS_DIST_DATA_ROOT "/ShellUI/videos"));
    }
    options.push_back(faq_item(
        ANIKETOS_DIST_DATA_ROOT "/ShellUI/videos \xC2\xB7 USB: /"
            ANIKETOS_DIST_DIR_NAME "/videos",
        "MP4, M4V"));
    break;
  }
  case Page::HomeBgImage: {
    options = {toggle(tr("vsh.home_image.enable"), OptionId::HomeImageEnabled,
                      g_settings.home_image_enabled)};
    if (g_settings.home_image_enabled) {
      const std::vector<std::string> &images = HomeVideo::Images();
      const bool empty = images.empty();
      options.push_back(toggle(tr("vsh.home_image.random"),
                               OptionId::HomeImageRandom,
                               g_settings.home_image_random));
      if (g_settings.home_image_random) {
        options.push_back(value(
            tr("vsh.home_image.source"),
            tr(empty ? "vsh.bg.no_images"
                     : "vsh.home_image.random_folder")));
        options.push_back(slider_int(
            tr("vsh.home_image.interval"), OptionId::HomeImageInterval,
            std::clamp(g_settings.home_image_interval, 5, 600), 5, 600, 5));
      } else if (!empty) {
        options.push_back(file_choice(tr("vsh.home_image.file"),
                                      OptionId::HomeImageFile, images,
                                      g_settings.home_image_path,
                                      tr("vsh.bg.no_images")));
      }
      options.push_back(
          action(tr("vsh.bg.refresh_list"), OptionId::HomeImageRefresh));
      if (empty)
        options.push_back(value(tr("vsh.home_image.file"),
                                tr("vsh.bg.no_images")));
      options.push_back(
          import_files(ANIKETOS_DIST_DATA_ROOT "/ShellUI/background"));
    }
    options.push_back(
        faq_item(ANIKETOS_DIST_DATA_ROOT "/ShellUI/background", "PNG, JPG, JPEG"));
    break;
  }
  case Page::HomeBgEffects:
    options = {slider_int(tr("vsh.home_bg.dim"), OptionId::HomeBackgroundDim,
                          g_settings.home_bg_dim, 0, 100, 5),
               slider_int(tr("vsh.home_bg.haze"), OptionId::HomeBackgroundHaze,
                          g_settings.home_bg_haze, 0, 100, 5),
               slider_int(tr("vsh.home_bg.vignette"),
                          OptionId::HomeBackgroundVignette,
                          g_settings.home_bg_vignette, 0, 100, 5),
               slider_int(tr("vsh.home_bg.edges"),
                          OptionId::HomeBackgroundEdges,
                          g_settings.home_bg_edges, 0, 100, 5)};
    break;
  case Page::HomeParticles: {
    options = {toggle(tr("vsh.home_particles.enable"),
                      OptionId::HomeParticlesEnabled,
                      g_settings.home_particles_enabled)};
    if (g_settings.home_particles_enabled) {
      options.push_back(strings(tr("vsh.home_particles.style"),
                                OptionId::HomeParticlesStyle,
                                tr(HomeParticles::StyleName(
                                    g_settings.home_particles_style)),
                                HomeParticles::StyleCount()));
      options.push_back(slider_int(tr("vsh.home_particles.count"),
                                   OptionId::HomeParticlesCount,
                                   g_settings.home_particles_count, 20, 150, 10));
      options.push_back(slider_int(tr("vsh.home_particles.hue"),
                                   OptionId::HomeParticlesHue,
                                   g_settings.home_particles_hue, 0, 355, 5));
      options.push_back(slider_int(tr("vsh.home_particles.speed"),
                                   OptionId::HomeParticlesSpeed,
                                   g_settings.home_particles_speed, 25, 300, 25));
      options.push_back(import_files(ANIKETOS_DIST_DATA_ROOT "/ShellUI/particles"));
    }
    options.push_back(faq_item(ANIKETOS_DIST_DATA_ROOT "/ShellUI/particles", "PNG"));
    break;
  }
  case Page::ShellClock:
    options.clear();
    if (g_settings.shell_clock_enabled) {
      options.push_back(submenu(Page::ShellClockTime));
      options.push_back(submenu(Page::ShellClockDate));
    }
    options.push_back(toggle(tr("vsh.clock.enable"), OptionId::ShellClockEnabled,
                             g_settings.shell_clock_enabled));
    options.push_back(action(tr("vsh.clock.reset"), OptionId::ShellClockReset));
    break;
  case Page::ShellClockTime: {
    const char *hour_formats[] = {tr("vsh.clock.system"),
                                  tr("vsh.clock.24_hour"),
                                  tr("vsh.clock.12_hour")};
    options = {
        choice(tr("vsh.clock.hour_format"), OptionId::ShellClockHourFormat,
               hour_formats, g_settings.shell_clock_hour_format),
        toggle(tr("vsh.clock.seconds"), OptionId::ShellClockSeconds,
               g_settings.shell_clock_show_seconds),
        slider_int(tr("vsh.clock.time_font_size"),
                   OptionId::ShellClockTimeFontSize,
                   g_settings.shell_clock_time_font_size, 24, 56, 1),
        color_slider(tr("vsh.clock.time_color"), OptionId::ColorClockTime),
    };
    break;
  }
  case Page::ShellClockDate: {
    const char *date_orders[] = {tr("vsh.clock.system"),
                                 tr("vsh.clock.order_dmy"),
                                 tr("vsh.clock.order_mdy"),
                                 tr("vsh.clock.order_ymd")};
    const char *month_styles[] = {tr("vsh.clock.numeric"),
                                  tr("vsh.clock.short"),
                                  tr("vsh.clock.long")};
    const char *weekday_styles[] = {tr("vsh.clock.off"),
                                    tr("vsh.clock.short"),
                                    tr("vsh.clock.long")};
    const char *separators[] = {tr("vsh.clock.system"), "/", ".", "-",
                                tr("vsh.clock.space"),
                                tr("vsh.clock.middle_dot")};
    options = {toggle(tr("vsh.clock.date"), OptionId::ShellClockDate,
                      g_settings.shell_clock_show_date)};
    if (g_settings.shell_clock_show_date) {
      options.push_back(choice(tr("vsh.clock.date_order"),
                               OptionId::ShellClockDateOrder, date_orders,
                               g_settings.shell_clock_date_order));
      options.push_back(choice(tr("vsh.clock.month_style"),
                               OptionId::ShellClockMonthStyle, month_styles,
                               g_settings.shell_clock_month_style));
      options.push_back(choice(tr("vsh.clock.weekday_style"),
                               OptionId::ShellClockWeekdayStyle,
                               weekday_styles,
                               g_settings.shell_clock_weekday_style));
      options.push_back(toggle(tr("vsh.clock.year"), OptionId::ShellClockYear,
                               g_settings.shell_clock_show_year));
      options.push_back(choice(tr("vsh.clock.date_separator"),
                               OptionId::ShellClockDateSeparator, separators,
                               g_settings.shell_clock_date_separator));
      options.push_back(slider_int(
          tr("vsh.clock.date_font_size"), OptionId::ShellClockDateFontSize,
          g_settings.shell_clock_date_font_size, 10, 28, 1));
      options.push_back(slider_int(
          tr("vsh.clock.date_spacing"), OptionId::ShellClockDateSpacing,
          g_settings.shell_clock_date_spacing, -80, 160, 1));
      options.push_back(color_slider(tr("vsh.clock.date_color"),
                                     OptionId::ColorClockDate));
    }
    break;
  }
  case Page::HomeTabs: {
    const auto tab_row = [&options](const char *title, OptionId id, int slot) {
      Option row = option_row(title, OptionType::Submenu, id);
      row.target = Page::HomeTabDetail;
      row.payload = static_cast<uint64_t>(slot);
      options.push_back(row);
    };
    const auto slot_title = [](const std::string &name, bool visible) {
      std::string title = HomeTabsStore::MenuName(name);
      if (title.empty())
        title = std::string(tr("vsh.m.tab_detail"));
      if (!visible)
        title += " " + std::string(tr("vsh.tiles.tab_hidden"));
      return title;
    };
    const std::string games = slot_title(
        HomeTabs::TabName(HomeTabs::StockTab::Games), true);
    const std::string media = slot_title(
        HomeTabs::TabName(HomeTabs::StockTab::Media), true);
    if (HomeTabsStore::StockVisible(HomeTabsStore::StockRow::Games))
      tab_row(games.c_str(), OptionId::HomeTabOpenGames, 0);
    if (HomeTabsStore::StockVisible(HomeTabsStore::StockRow::Media))
      tab_row(media.c_str(), OptionId::HomeTabOpenMedia, 0);
    for (const HomeTabsStore::TabView &tab : HomeTabsStore::Tabs(false)) {
      const std::string title = slot_title(tab.name, tab.visible);
      tab_row(title.c_str(), OptionId::HomeTabOpenCustom, tab.slot);
    }
    const int free_slot = HomeTabsStore::FirstFreeSlot();
    if (free_slot >= 0) {
      Option add = action(tr("vsh.tiles.add_tab"), OptionId::HomeTabCreate);
      add.payload = static_cast<uint64_t>(free_slot);
      options.push_back(add);
    }
    options.push_back(action(tr("vsh.tiles.restore_tab_names"),
                             OptionId::HomeTabRestoreDefaults));
    break;
  }
  case Page::HomeTabDetail: {
    const bool custom = s_home_tab_detail.kind == HomeTabDetailKind::Custom;
    if (!custom) {
      const bool games = s_home_tab_detail.kind == HomeTabDetailKind::Games;
      const std::vector<std::string> order = HomeTabsStore::TabOrder();
      const std::string token = games ? "game" : "media";
      const auto at = std::find(order.begin(), order.end(), token);
      Option icon = submenu(Page::HomeTabIcon);
      icon.payload = games ? 0 : 1;
      options = {action(tr("vsh.tiles.rename_tab"),
                        games ? OptionId::HomeTabRenameGames
                              : OptionId::HomeTabRenameMedia),
                 icon};
      if (at != order.end() && at != order.begin()) {
        Option row = action(tr("vsh.tiles.move_left"),
                            OptionId::HomeTabStockMoveLeft);
        row.payload = games ? 0 : 1;
        options.push_back(row);
      }
      if (at != order.end() && at + 1 != order.end()) {
        Option row = action(tr("vsh.tiles.move_right"),
                            OptionId::HomeTabStockMoveRight);
        row.payload = games ? 0 : 1;
        options.push_back(row);
      }
      options.push_back(action(tr("vsh.tiles.reset_tab"), OptionId::HomeTabReset));
      options.push_back(action(tr("vsh.tiles.delete_tab"),
                               games ? OptionId::HomeTabDeleteGames
                                     : OptionId::HomeTabDeleteMedia));
      break;
    }
    const int slot = std::clamp(s_home_tab_detail.slot, 0,
                                HomeTabsStore::kMaxCustomTabs - 1);
    if (!HomeTabsStore::SlotUsed(slot)) {
      Option create =
          action(tr("vsh.tiles.add_tab"), OptionId::HomeTabCreate);
      create.payload = static_cast<uint64_t>(slot);
      options = {create};
      break;
    }
    s_home_tab_visible = HomeTabsStore::SlotVisible(slot);
    Option icon = submenu(Page::HomeTabIcon);
    icon.payload = static_cast<uint64_t>(slot);
    Option show = toggle(tr("vsh.tiles.show_tab"), OptionId::HomeTabToggle,
                         s_home_tab_visible);
    show.payload = static_cast<uint64_t>(slot);
    const auto add_action = [&options, slot](const char *title, OptionId id) {
      Option entry = action(title, id);
      entry.payload = static_cast<uint64_t>(slot);
      options.push_back(entry);
    };
    add_action(tr("vsh.tiles.rename_tab"), OptionId::HomeTabRename);
    options.push_back(icon);
    options.push_back(show);
    const std::string token = std::string("c") + static_cast<char>('1' + slot);
    const std::vector<std::string> order = HomeTabsStore::TabOrder();
    const auto at = std::find(order.begin(), order.end(), token);
    if (at != order.end() && at != order.begin())
      add_action(tr("vsh.tiles.move_left"), OptionId::HomeTabMoveLeft);
    if (at != order.end() && at + 1 != order.end())
      add_action(tr("vsh.tiles.move_right"), OptionId::HomeTabMoveRight);
    add_action(tr("vsh.tiles.delete_tab"), OptionId::HomeTabDelete);
    break;
  }
  case Page::HomeTabIcon: {
    const bool custom = s_home_tab_detail.kind == HomeTabDetailKind::Custom;
    const bool games = s_home_tab_detail.kind == HomeTabDetailKind::Games;
    const int slot = custom ? std::clamp(s_home_tab_detail.slot, 0,
                                         HomeTabsStore::kMaxCustomTabs - 1)
                            : 0;
    const auto make = [slot](const char *title, OptionId id) {
      Option entry = action(title, id);
      entry.payload = static_cast<uint64_t>(slot);
      return entry;
    };
    options = {
        make(tr("vsh.tiles.icon_choose"),
             custom ? OptionId::HomeTabIcon
                    : (games ? OptionId::HomeTabIconGames
                             : OptionId::HomeTabIconMedia)),
        make(tr("vsh.tiles.icon_none"), OptionId::HomeTabIconNone),
    };
    break;
  }
  case Page::ShellTiles:
    options = {submenu(Page::HomeTileShape),
               submenu(Page::HomeGameIcons)};
    break;
  case Page::HomeTileShape: {
    const char *shapes[] = {tr("vsh.tiles.shape_standard"),
                            tr("vsh.tiles.shape_rounded"),
                            tr("vsh.tiles.shape_circle")};
    int shape = !g_settings.shell_tiles_circular
                    ? 0
                    : (g_settings.shell_tiles_corner_radius >= 100 ? 2 : 1);
    options = {choice(tr("vsh.tiles.shape"), OptionId::ShellTilesShape, shapes,
                      shape)};
    if (shape == 1)
      options.push_back(slider_int(
          tr("vsh.tiles.rounding"), OptionId::ShellTilesCornerRadius,
          std::clamp(g_settings.shell_tiles_corner_radius, 0, 100), 0, 100, 5));
    break;
  }
  case Page::HomeGameIcons:
    options = {toggle(tr("vsh.game_icons.enable"), OptionId::GameIconsEnabled,
                      g_settings.game_icons_enabled)};
    if (g_settings.game_icons_enabled)
      options.push_back(submenu(Page::HomeGameIconChange));
    break;
  case Page::HomeGameIconChange: {
    const std::vector<GameIcons::GameEntry> games = GameIcons::Games(false);
    const std::vector<GameIcons::IconFile> files = GameIcons::IconFiles(false);
    if (!games.empty())
      s_game_icon_game = std::min(s_game_icon_game, games.size() - 1);
    if (!files.empty())
      s_game_icon_file = std::min(s_game_icon_file, files.size() - 1);
    if (games.empty()) {
      options = {value(tr("vsh.game_icons.game_select"),
                       tr("vsh.game_icons.no_games")),
                 import_files(ANIKETOS_DIST_DATA_ROOT "/ShellUI/icons"),
                 faq_item(ANIKETOS_DIST_DATA_ROOT "/ShellUI/icons",
                          "PNG, JPG, JPEG, GIF, WebP")};
      break;
    }
    const GameIcons::GameEntry &game = games[s_game_icon_game];
    if (!files.empty()) {
      for (size_t i = 0; i < files.size(); ++i)
        if (files[i].path == game.icon) {
          s_game_icon_file = i;
          break;
        }
    }
    options = {strings(tr("vsh.game_icons.game_select"),
                       OptionId::GameIconGame, game.name.c_str(),
                       static_cast<int>(games.size()))};
    if (files.empty()) {
      options.push_back(value(tr("vsh.game_icons.no_icons"), ""));
    } else {
      const GameIcons::IconFile &file = files[s_game_icon_file];
      options.push_back(strings(tr("vsh.game_icons.icon"),
                                OptionId::GameIconFile, file.name.c_str(),
                                static_cast<int>(files.size())));
    }
    if (game.custom)
      options.push_back(action(tr("vsh.game_icons.remove"),
                               OptionId::GameIconRemove));
    options.push_back(import_files(ANIKETOS_DIST_DATA_ROOT "/ShellUI/icons"));
    options.push_back(faq_item(ANIKETOS_DIST_DATA_ROOT "/ShellUI/icons",
                               "PNG, JPG, JPEG, GIF, WebP"));
    break;
  }
  case Page::HomeProfile:
  case Page::HomeAvatar: {
    const char *dots[] = {tr("vsh.home_presence.system"),
                          tr("vsh.home_presence.online"),
                          tr("vsh.home_presence.busy"),
                          tr("vsh.home_presence.offline")};
    options = {toggle(tr("vsh.account_avatar.enable"),
                      OptionId::AccountAvatarEnabled,
                      g_settings.account_avatar_enabled)};
    if (g_settings.account_avatar_enabled) {
      const std::vector<std::string> &files = AccountAvatar::Files();
      if (files.empty())
        options.push_back(value(tr("vsh.account_avatar.no_files"), ""));
      else
        options.push_back(file_choice(
            tr("vsh.account_avatar.file"), OptionId::AccountAvatarFile, files,
            g_settings.account_avatar_path, tr("vsh.account_avatar.no_files")));
    }
    options.push_back(choice(tr("vsh.home_presence.dot"),
                             OptionId::HomePresenceDot, dots,
                             g_settings.home_presence_dot));
    if (g_settings.account_avatar_enabled) {
      options.push_back(action(tr("vsh.account_avatar.refresh"),
                               OptionId::AccountAvatarRefresh));
      options.push_back(import_files(ANIKETOS_DIST_DATA_ROOT "/ShellUI/avatars"));
    }
    options.push_back(faq_item(ANIKETOS_DIST_DATA_ROOT "/ShellUI/avatars",
                               "GIF, WebP, PNG, JPG, JPEG"));
    break;
  }
  default:
    break;
  }
}

void system_look_pages(Page page, std::vector<Option> &options) {
  switch (page) {
  case Page::SystemCustomize: {
    const int count = AniketosTheme::ToggleStyles::Count();
    const int style = std::clamp(g_settings.shell_toggle_style, 0, count - 1);
    const char *name = AniketosTheme::ToggleStyles::Name(style);
    options = {submenu(Page::GlobalCustomization),
               submenu(Page::ShellBackground),
               submenu(Page::ShellOutline),
               submenu(Page::ShellUIPanels),
               submenu(Page::IconColor),
               submenu(Page::SystemBranding),
               strings(tr("vsh.m.system_controls"), OptionId::ShellToggleStyle,
                       name ? name : tr("vsh.toggles.system"), count),
               submenu(Page::SystemFont)};
    break;
  }
  case Page::GlobalCustomization: {
    options = {toggle(tr("vsh.global_theme.enable"), OptionId::GlobalThemeEnabled,
                      g_settings.vsh_global_theme_enabled)};
    if (g_settings.vsh_global_theme_enabled) {
      options.push_back(color_slider(tr("vsh.global_theme.color"),
                                     OptionId::ColorGlobal));
      options.push_back(separator());
      options.push_back(color_animation_choice(
          tr("vsh.global_theme.animation"), OptionId::GlobalThemeAnimation));
      if (g_settings.vsh_color_animation != 0)
        options.push_back(slider_int(
            tr("vsh.global_theme.animation_speed"),
            OptionId::GlobalThemeAnimationSpeed,
            g_settings.vsh_color_animation_speed, 25, 400, 25));
    }
    options.push_back(
        action(tr("vsh.global_theme.reset"), OptionId::GlobalThemeReset));
    break;
  }
  case Page::ShellBackground: {
    const AniketosTheme::ThemeConfig config =
        AniketosTheme::ConfigFromSettings(g_settings);
    const bool colors_supported =
        AniketosTheme::NativeShellBackground::ColorsSupported();
    if (!colors_supported) {
      options = {
          toggle(tr("vsh.bg.force_home"), OptionId::ShellBackgroundForceHome,
                 g_settings.shell_background_force_home),
          strings(tr("vsh.bg.native_particles"),
                  OptionId::ShellBackgroundParticles,
                  AniketosTheme::NativeShellBackground::ParticleModeName(
                      config.particles),
                  AniketosTheme::NativeShellBackground::ParticleModeCount()),
          action(tr("vsh.bg.restore_original"), OptionId::ShellRestoreOriginal),
      };
      break;
    }
    options = {toggle(tr("vsh.bg.enable_native"), OptionId::ShellBackgroundEnabled,
                      g_settings.shell_background_enabled)};
    if (g_settings.shell_background_enabled) {
      options.push_back(toggle(tr("vsh.bg.force_home"),
                               OptionId::ShellBackgroundForceHome,
                               g_settings.shell_background_force_home));
      options.push_back(color_slider(tr("vsh.bg.glow_particles_color"),
                                     OptionId::ColorGlow));
      options.push_back(slider_int(tr("vsh.col.glow_intensity"),
                                   OptionId::ShellGlowIntensity,
                                   g_settings.shell_background_glow_intensity, 0,
                                   200, 5));
      options.push_back(separator());
      options.push_back(strings(
          tr("vsh.bg.animation"), OptionId::ShellBackgroundAnimation,
          animation_mode_name(g_settings.shell_background_animation),
          AniketosTheme::AnimationModeCount()));
      if (g_settings.shell_background_animation != 0)
        options.push_back(slider_int(
            tr("vsh.bg.animation_speed"),
            OptionId::ShellBackgroundAnimationSpeed,
            g_settings.shell_background_animation_speed, 25, 400, 25));
      options.push_back(strings(
          tr("vsh.bg.native_particles"), OptionId::ShellBackgroundParticles,
          AniketosTheme::NativeShellBackground::ParticleModeName(config.particles),
          AniketosTheme::NativeShellBackground::ParticleModeCount()));
    }
    options.push_back(
        action(tr("vsh.bg.restore_original"), OptionId::ShellRestoreOriginal));
    break;
  }
  case Page::ShellOutline: {
    const bool sync_shown =
        AniketosTheme::NativeShellBackground::ColorsSupported();
    options = {toggle(tr("vsh.tiles.custom_outline"),
                      OptionId::ShellTilesOutlineEnabled,
                      g_settings.shell_tiles_outline_enabled)};
    if (g_settings.shell_tiles_outline_enabled) {
      if (sync_shown)
        options.push_back(toggle(tr("vsh.tiles.sync_background"),
                                 OptionId::ShellTilesOutlineSyncBackground,
                                 g_settings.shell_tiles_outline_sync_background));
      if (sync_shown && g_settings.shell_tiles_outline_sync_background) {
        options.push_back(value(tr("vsh.tiles.active_source"),
                                tr("vsh.tiles.source_background")));
      } else {
        options.push_back(
            color_slider(tr("vsh.col.outline.color"), OptionId::ColorOutline));
        options.push_back(separator());
        options.push_back(strings(
            tr("vsh.tiles.outline_animation"),
            OptionId::ShellTilesOutlineAnimation,
            animation_mode_name(g_settings.shell_tiles_outline_animation),
            AniketosTheme::AnimationModeCount()));
        if (g_settings.shell_tiles_outline_animation != 0)
          options.push_back(slider_int(
              tr("vsh.tiles.outline_animation_speed"),
              OptionId::ShellTilesOutlineAnimationSpeed,
              g_settings.shell_tiles_outline_animation_speed, 25, 400, 25));
      }
    }
    options.push_back(action(tr("vsh.tiles.reset"), OptionId::ShellOutlineReset));
    break;
  }
  case Page::ShellUIPanels:
    options = {toggle(tr("vsh.panels.custom"), OptionId::ShellUIPanelsEnabled,
                      g_settings.shell_ui_panels_enabled)};
    if (g_settings.shell_ui_panels_enabled) {
      options.push_back(color_slider(tr("vsh.panels.color"), OptionId::ColorPanels));
      options.push_back(slider_int(tr("vsh.panels.tint_strength"),
                                   OptionId::ShellUIPanelsStrength,
                                   g_settings.shell_ui_panels_strength, 0, 100, 5));
      options.push_back(slider_int(tr("vsh.panels.opacity"),
                                   OptionId::ShellUIPanelsOpacity,
                                   g_settings.shell_ui_panels_opacity, 0, 200, 5));
      options.push_back(separator());
      options.push_back(strings(tr("vsh.panels.animation"),
                                OptionId::ShellUIPanelsAnimation,
                                animation_mode_name(g_settings.shell_ui_panels_animation),
                                AniketosTheme::AnimationModeCount()));
      if (g_settings.shell_ui_panels_animation != 0)
        options.push_back(slider_int(
            tr("vsh.panels.animation_speed"),
            OptionId::ShellUIPanelsAnimationSpeed,
            g_settings.shell_ui_panels_animation_speed, 25, 400, 25));
    }
    options.push_back(
        action(tr("vsh.panels.reset"), OptionId::ShellUIPanelsReset));
    break;
  case Page::IconColor: {
    options = {toggle(tr("vsh.icon_color.enable"), OptionId::IconColorEnabled,
                      g_settings.system_icon_color_enabled)};
    if (g_settings.system_icon_color_enabled) {
      const int animation = g_settings.system_icon_color_animation == 1 ? 1 : 0;
      options.push_back(color_slider(tr("vsh.icon_color.color"),
                                     OptionId::ColorIcon));
      options.push_back(separator());
      options.push_back(strings(tr("vsh.icon_color.animation"),
                                OptionId::IconColorAnimation,
                                animation == 1 ? tr("vsh.icon_color.rainbow")
                                               : tr("vsh.animation.static"),
                                2));
      if (animation == 1)
        options.push_back(slider_int(
            tr("vsh.icon_color.animation_speed"),
            OptionId::IconColorAnimationSpeed,
            g_settings.system_icon_color_animation_speed, 25, 400, 25));
    }
    options.push_back(
        action(tr("vsh.icon_color.reset"), OptionId::IconColorReset));
    break;
  }
  case Page::SystemBranding: {
    const char *hen_icons[] = {tr("vsh.hen_icon.logo"),
                               tr("vsh.hen_icon.toolbox")};
    options = {choice(tr("vsh.hen_icon.title"), OptionId::HenButtonIcon,
                      hen_icons, g_settings.hen_button_icon),
               toggle(tr("vsh.logo.enable"), OptionId::LogoColorEnabled,
                      g_settings.logo_color_enabled)};
    if (g_settings.logo_color_enabled)
      options.push_back(color_slider(tr("vsh.logo.color"), OptionId::ColorLogo));
    options.push_back(
        action(tr("vsh.logo.reset"), OptionId::SystemBrandingReset));
    break;
  }
  case Page::SystemFont: {
    options = {toggle(tr("vsh.font.enable"), OptionId::CustomFontEnabled,
                      g_settings.custom_font_enabled)};
    if (g_settings.custom_font_enabled)
      options.push_back(file_choice(
          tr("vsh.font.file"), OptionId::CustomFontFile,
          AniketosTheme::CustomFont::Files(), g_settings.custom_font_path,
          tr("vsh.font.none")));
    options.push_back(
        action(tr("vsh.font.refresh"), OptionId::CustomFontRefresh));
    options.push_back(import_files(ANIKETOS_DIST_DATA_ROOT "/fonts"));
    options.push_back(faq_item(ANIKETOS_DIST_DATA_ROOT "/fonts", "TTF, OTF"));
    break;
  }
  default:
    break;
  }
}

void overlay_pages(Page page, std::vector<Option> &options) {
  switch (page) {
  case Page::OSD:
    options = {submenu(Page::HomeScreenOSD), submenu(Page::PerformanceOSD)};
    break;
  case Page::HomeScreenOSD:
    options = {toggle(tr("vsh.m.osd_home_enable"), OptionId::OverlayEnabled,
                      g_settings.home_osd_enabled)};
    if (g_settings.home_osd_enabled) {
      options.push_back(separator());
      options.push_back(toggle(tr("vsh.overlay.fps"), OptionId::OverlayFps,
                               g_settings.home_osd_fps));
      options.push_back(toggle(tr("vsh.overlay.viewport"),
                               OptionId::OverlayResolution,
                               g_settings.overlay_resolution));
      options.push_back(separator());
      options.push_back(toggle(tr("vsh.overlay.cpu"), OptionId::OverlayCpu,
                               g_settings.home_osd_cpu));
      options.push_back(toggle(tr("vsh.overlay.soc"), OptionId::OverlaySoc,
                               g_settings.home_osd_gpu));
      options.push_back(toggle(tr("vsh.overlay.fan"), OptionId::OverlayFan,
                               g_settings.home_osd_fan));
      options.push_back(separator());
      options.push_back(toggle(tr("vsh.overlay.ram"), OptionId::OverlayRam,
                               g_settings.home_osd_ram));
      options.push_back(toggle(tr("vsh.overlay.free_ram"),
                               OptionId::OverlayFreeRam,
                               g_settings.overlay_free_ram));
      options.push_back(toggle(tr("vsh.overlay.storage"),
                               OptionId::OverlayStorage,
                               g_settings.overlay_storage));
      options.push_back(separator());
      options.push_back(toggle(tr("vsh.overlay.firmware"),
                               OptionId::OverlayFirmware,
                               g_settings.overlay_firmware));
      options.push_back(toggle(tr("vsh.overlay.uptime"), OptionId::OverlayUptime,
                               g_settings.overlay_uptime));
      options.push_back(toggle(tr("vsh.overlay.ip"), OptionId::OverlayIp,
                               g_settings.home_osd_ip));
      options.push_back(separator());
      options.push_back(submenu(Page::HomeScreenOSDSettings));
    }
    break;
  case Page::HomeScreenOSDSettings: {
    const char *temperature[] = {tr("vsh.unit.celsius"),
                                 tr("vsh.unit.fahrenheit"),
                                 tr("vsh.unit.kelvin")};
    const char *memory[] = {"KB", "MB", "GB"};
    const char *horizontal[] = {tr("vsh.pos.left"), tr("vsh.pos.center"),
                                tr("vsh.pos.right")};
    const char *vertical[] = {tr("vsh.pos.top"), tr("vsh.pos.center"),
                              tr("vsh.pos.bottom")};
    options = {
        choice(tr("vsh.ovs.horizontal"), OptionId::OverlayHorizontal,
               horizontal, g_settings.overlay_horizontal),
        choice(tr("vsh.ovs.vertical"), OptionId::OverlayVertical, vertical,
               g_settings.overlay_vertical),
        separator(),
        slider_float(tr("vsh.common.text_size"), OptionId::OverlayTextSize,
                     g_settings.overlay_text_size, 12.0f, 48.0f, 1.0f, 0),
        slider_int(tr("vsh.ovs.refresh"), OptionId::OverlayRefresh,
                   g_settings.overlay_refresh_seconds, 1, 10, 1),
        separator(),
        choice(tr("vsh.ovs.temp_type"), OptionId::OverlayTempUnit, temperature,
               g_settings.overlay_temp_unit),
        choice(tr("vsh.ovs.ram_type"), OptionId::OverlayMemoryUnit, memory,
               g_settings.overlay_memory_unit),
    };
    if (g_settings.home_osd_fps)
      options.push_back(slider_int(tr("vsh.ovs.fps_precision"),
                                   OptionId::OverlayFpsPrecision,
                                   g_settings.overlay_fps_precision, 0, 5, 1));
    break;
  }
  case Page::PerformanceOSD: {
    const char *positions[] = {tr("vsh.pos.top"), tr("vsh.pos.bottom")};
    options = {toggle(tr("vsh.game_overlay.enabled"),
                      OptionId::PerformanceOverlayEnabled,
                      g_settings.overlay_enabled)};
    if (g_settings.overlay_enabled) {
      options.push_back(separator());
      options.push_back(toggle(tr("vsh.game_overlay.background"),
                               OptionId::PerformanceOverlayBackground,
                               g_settings.overlay_background));
      options.push_back(choice(tr("vsh.game_overlay.position"),
                               OptionId::PerformanceOverlayPosition, positions,
                               g_settings.overlay_pos == 2 ? 1 : 0));
      options.push_back(separator());
      options.push_back(toggle(tr("vsh.m.game_fps"),
                               OptionId::PerformanceOverlayFps,
                               g_settings.overlay_fps));
      options.push_back(toggle(tr("vsh.game_overlay.cpu"),
                               OptionId::PerformanceOverlayCpu,
                               g_settings.overlay_cpu));
      options.push_back(toggle(tr("vsh.game_overlay.all_cpu"),
                               OptionId::PerformanceOverlayAllCpuUsage,
                               g_settings.all_cpu_usage));
      options.push_back(toggle(tr("vsh.game_overlay.gpu"),
                               OptionId::PerformanceOverlayGpu,
                               g_settings.overlay_gpu));
      options.push_back(toggle(tr("vsh.game_overlay.memory"),
                               OptionId::PerformanceOverlayRam,
                               g_settings.overlay_ram));
      options.push_back(toggle(tr("vsh.m.game_fan"),
                               OptionId::PerformanceOverlayFan,
                               g_settings.overlay_fan));
      options.push_back(toggle(tr("vsh.game_overlay.ip"),
                               OptionId::PerformanceOverlayIp,
                               g_settings.overlay_ip));
    }
    options.push_back(value(tr("vsh.m.game_note"), ""));
    break;
  }
  default:
    break;
  }
}

void menu_look_pages(Page page, std::vector<Option> &options) {
  switch (page) {
  case Page::Customize:
    options = {submenu(Page::MenuAppearance), submenu(Page::MenuText),
               submenu(Page::ScalePosition),
               toggle(tr("vsh.m.shortcut_hint"), OptionId::MenuControls,
                      g_settings.vsh_show_controls)};
    break;
  case Page::MenuAppearance: {
    const int appearance = std::clamp(g_settings.vsh_menu_appearance, 0, 1);
    options = {
        strings(tr("vsh.appearance.mode"), OptionId::MenuAppearanceSelector,
                tr(appearance == 1 ? "vsh.appearance.light"
                                   : "vsh.appearance.dark"),
                2),
        separator(),
        color_slider(tr("vsh.menu.accent"), OptionId::ColorMenuRight),
        color_animation_choice(tr("vsh.animation.color_mode"),
                               OptionId::MenuColorAnimation),
    };
    if (g_settings.vsh_color_animation != 0)
      options.push_back(animation_speed_slider(
          OptionId::MenuColorAnimationSpeed,
          g_settings.vsh_color_animation_speed));
    options.push_back(separator());
    options.push_back(slider_int(
        tr("vsh.menu.opacity"), OptionId::MenuOpacity,
        std::clamp(g_settings.vsh_menu_opacity, 0, 100), 0, 100, 5));
    options.push_back(separator());
    options.push_back(toggle(tr("vsh.menu.particles"), OptionId::MenuParticles,
                             g_settings.vsh_menu_particles));
    if (g_settings.vsh_menu_particles) {
      const int styles = std::max(1, HomeParticles::StyleCount());
      options.push_back(strings(
          tr("vsh.home_particles.style"), OptionId::MenuParticlesStyle,
          tr(HomeParticles::StyleName(g_settings.vsh_menu_particles_style)),
          styles));
      options.push_back(slider_int(
          tr("vsh.menu.particles_count"), OptionId::MenuParticlesCount,
          std::clamp((g_settings.vsh_menu_particles_count + 5) / 10 * 10, 10,
                     100),
          10, 100, 10));
      options.push_back(slider_int(
          tr("vsh.menu.particles_speed"), OptionId::MenuParticlesSpeed,
          std::clamp(g_settings.vsh_menu_particles_speed, 25, 200), 25, 200,
          25));
    }
    break;
  }
  case Page::MenuText:
    options = {slider_float(tr("vsh.common.text_size"), OptionId::MenuTextSize,
                            g_settings.vsh_text_size, 12.0f, 48.0f, 1.0f, 0)};
    if (!g_settings.custom_font_enabled)
      options.push_back(slider_int(
          tr("vsh.text.font_weight"), OptionId::MenuFontWeight,
          std::clamp(g_settings.vsh_font_weight, 0, 2), 0, 2, 1));
    break;
  case Page::ScalePosition: {
    const char *const positions[] = {tr("vsh.pos.left"),
                                     tr("vsh.pos.center"),
                                     tr("vsh.pos.right")};
    const char *const rail_positions[] = {
        tr("vsh.pos.right"), tr("vsh.pos.left"), tr("vsh.pos.bottom"),
        tr("vsh.pos.top")};
    const int rail_position = std::clamp(g_settings.vsh_rail_position, 0, 4);
    options = {
        slider_float(tr("vsh.scale.menu_scale"), OptionId::MenuScale,
                     g_settings.vsh_menu_scale, 0.60f, 1.50f, 0.05f, 2),
        slider_float(tr("vsh.set.menu_width"), OptionId::MenuWidth,
                     g_settings.vsh_menu_width, 300.0f, 750.0f, 3.0f, 0),
        separator(),
        choice(tr("vsh.set.menu_position"), OptionId::MenuPosition, positions,
               g_settings.vsh_menu_position),
        strings(tr("vsh.set.rail_position"), OptionId::MenuRailPosition,
                rail_position < 4 ? rail_positions[rail_position]
                                  : tr("vsh.pos.free"),
                4),
        slider_int(tr("vsh.set.rail_size"), OptionId::MenuRailSize,
                   std::clamp(g_settings.vsh_rail_size, 50, 150), 50, 150, 5),
        slider_int(tr("vsh.set.rail_curve"), OptionId::MenuRailCurve,
                   std::clamp(g_settings.vsh_rail_curve, 0, 100), 0, 100, 5),
        separator(),
        toggle(tr("vsh.set.edit_position"), OptionId::MenuMove, s_moving),
        toggle(tr("vsh.set.edit_rail_position"), OptionId::MenuRailMove,
               s_rail_moving),
        action(tr("vsh.scale.reset_position"), OptionId::MenuResetPosition),
        action(tr("vsh.menu.reset_look"), OptionId::MenuResetLook),
    };
    break;
  }
  default:
    break;
  }
}

void top_level_pages(Page page, std::vector<Option> &options) {
  switch (page) {
  case Page::Main:
    options = {submenu(Page::ConsoleManagement), submenu(Page::Controller),
               submenu(Page::HomeScreen), submenu(Page::SystemCustomize),
               submenu(Page::OSD), submenu(Page::Keyboard),
               submenu(Page::Debug), submenu(Page::Customize),
               submenu(Page::Settings)};
    break;
  case Page::Keyboard:
    options = {
        toggle(tr("vsh.osk_glyph_key"), OptionId::OskGlyphKey,
               g_settings.osk_glyph_key),
        toggle(tr("vsh.osk_emoji"), OptionId::OskEmoji, g_settings.osk_emoji),
        toggle(tr("vsh.mouse_control"), OptionId::MouseControl,
               g_settings.mouse_control_enabled),
    };
    break;
  case Page::Debug:
    options = {
        toggle(tr("vsh.m.devkit_info"), OptionId::DevkitOverlayInfo,
               g_settings.devkit_overlay_info),
        toggle(tr("vsh.m.devkit_expired"), OptionId::DevkitOverlayExpired,
               g_settings.devkit_overlay_expired),
    };
    break;
  case Page::Settings:
    options = {
        toggle(tr("vsh.m.customization"), OptionId::CustomizationEnabled,
               g_settings.shell_customization_enabled),
        action(tr("vsh.power.refresh_home"), OptionId::RefreshHome),
        action(tr("vsh.m.restart_ui"), OptionId::RestartShell),
        action(tr("vsh.m.reset"), OptionId::ResetConfig),
        action(tr("vsh.m.unload"), OptionId::UnloadStack),
    };
    break;
  default:
    break;
  }
}

std::vector<Option> build_page(Page page) {
  std::vector<Option> options;
  top_level_pages(page, options);
  console_pages(page, options);
  controller_pages(page, options);
  home_pages(page, options);
  system_look_pages(page, options);
  overlay_pages(page, options);
  menu_look_pages(page, options);
  return options;
}
