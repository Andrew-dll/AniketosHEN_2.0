const char *tr(const char *key) { return toolbox_i18n::tr(key); }

const char *tr_or(const char *key, const char *fallback) {
  const char *text = tr(key);
  return text && std::strcmp(text, key) != 0 ? text : fallback;
}

std::string page_title(Page page) {
  switch (page) {
  case Page::Main: return tr("vsh.m.main");
  case Page::ConsoleManagement: return tr("vsh.m.console");
  case Page::DateTime: return tr_or("vsh.m.datetime", "Date and Time");
  case Page::DiscPlayer: return tr_or("vsh.m.disc_player", "Disc Player");
  case Page::Information: return tr("vsh.m.info");
  case Page::HiddenApps: return tr("vsh.m.hidden_apps");
  case Page::SystemTiles: return tr("vsh.m.system_tiles");
  case Page::Power: return tr("vsh.m.power");
  case Page::Fan: return tr("vsh.m.fan");
  case Page::PowerIndicator: return tr("vsh.m.power_light");
  case Page::Buzzer: return tr("vsh.m.buzzer");
  case Page::Controller: return tr("vsh.m.controller");
  case Page::ControllerLightBar: return tr("controller.lightbar");
  case Page::ControllerLeds: return tr("controller.leds");
  case Page::ControllerVibration: return tr("controller.vibration");
  case Page::ControllerSpeaker: return tr("controller.speaker");
  case Page::ControllerDs4: return tr("controller.ds4");
  case Page::HomeScreen: return tr("vsh.m.home");
  case Page::Folders: return tr("vsh.m.folders");
  case Page::FolderDetail: {
    const std::vector<FolderSummary> folders = folder_list();
    if (s_folder_detail_index >= 0 &&
        static_cast<size_t>(s_folder_detail_index) < folders.size())
      return folders[static_cast<size_t>(s_folder_detail_index)].name;
    return tr("vsh.m.folders");
  }
  case Page::FolderGame: {
    const std::vector<FolderSummary> folders = folder_list();
    if (s_folder_detail_index >= 0 &&
        static_cast<size_t>(s_folder_detail_index) < folders.size()) {
      const std::vector<std::string> &titles =
          folders[static_cast<size_t>(s_folder_detail_index)].titles;
      if (s_folder_game_index >= 0 &&
          static_cast<size_t>(s_folder_game_index) < titles.size()) {
        const std::string &id = titles[static_cast<size_t>(s_folder_game_index)];
        std::string name = AniketosShell::TitleInfo::ReadName(id);
        return name.empty() ? id : name;
      }
    }
    return tr("vsh.m.folders");
  }
  case Page::FolderAddGame: return tr("vsh.folders.add_games");
  case Page::HomeBackground: return tr("vsh.m.home_bg");
  case Page::HomeBgVideo: return tr("vsh.m.home_bg_video");
  case Page::HomeBgImage: return tr("vsh.m.home_bg_picture");
  case Page::HomeBgEffects: return tr("vsh.m.home_bg_effects");
  case Page::HomeParticles: return tr("vsh.m.home_particles");
  case Page::ShellClock: return tr("vsh.m.clock");
  case Page::ShellClockTime: return tr("vsh.m.clock_time");
  case Page::ShellClockDate: return tr("vsh.m.clock_date");
  case Page::HomeTabs: return tr("vsh.m.tabs");
  case Page::HomeTabDetail: {
    if (s_home_tab_detail.kind == HomeTabDetailKind::Custom) {
      const int slot =
          std::clamp(s_home_tab_detail.slot, 0, HomeTabsStore::kMaxCustomTabs - 1);
      const std::string name =
          HomeTabsStore::MenuName(HomeTabsStore::SlotName(slot));
      if (!name.empty())
        return name;
    } else {
      const HomeTabs::StockTab tab =
          s_home_tab_detail.kind == HomeTabDetailKind::Games
              ? HomeTabs::StockTab::Games
              : HomeTabs::StockTab::Media;
      const std::string name = HomeTabsStore::MenuName(HomeTabs::TabName(tab));
      if (!name.empty())
        return name;
    }
    return tr("vsh.m.tab_detail");
  }
  case Page::HomeTabIcon: return tr("vsh.tiles.tab_icon");
  case Page::ShellTiles: return tr("vsh.m.tiles");
  case Page::HomeTileShape: return tr("vsh.tiles.shape");
  case Page::HomeGameIcons: return tr("vsh.m.game_icons");
  case Page::HomeGameIconChange: return tr("vsh.m.change_icon");
  case Page::HomeProfile: return tr("vsh.m.profile");
  case Page::HomeAvatar: return tr("vsh.m.avatar");
  case Page::SystemCustomize: return tr("vsh.m.system_look");
  case Page::IconColor: return tr("vsh.m.icon_color");
  case Page::SystemBranding: return tr("vsh.m.system_branding");
  case Page::SystemFont: return tr("vsh.m.system_font");
  case Page::GlobalCustomization: return tr("vsh.m.global_theme");
  case Page::ShellBackground: return tr("vsh.m.system_bg");
  case Page::ShellOutline: return tr("vsh.m.outlines");
  case Page::ShellUIPanels: return tr("vsh.m.panels");
  case Page::OSD: return tr("vsh.m.overlays");
  case Page::HomeScreenOSD: return tr("vsh.m.osd_home");
  case Page::HomeScreenOSDSettings: return tr("vsh.m.osd_home_settings");
  case Page::PerformanceOSD: return tr("vsh.m.osd_game");
  case Page::Customize: return tr("vsh.m.menu_look");
  case Page::MenuAppearance: return tr("vsh.m.menu_appearance");
  case Page::MenuText: return tr("vsh.m.menu_text");
  case Page::ScalePosition: return tr("vsh.m.size_position");
  case Page::Keyboard: return tr("vsh.m.keyboard");
  case Page::Debug: return tr("vsh.m.debug");
  case Page::Settings: return tr("vsh.m.hen");
  case Page::Services: return tr_or("vsh.m.services", "Services");
  }
  return kMenuBrandName;
}

int theme_channel(float value) {
  return static_cast<int>(std::lround(std::clamp(value, 0.0f, 1.0f) *
                                      255.0f));
}

const char *animation_mode_name(int setting) {
  const auto mode = static_cast<AniketosTheme::AnimationMode>(
      std::clamp(setting, 0, AniketosTheme::AnimationModeCount() - 1));
  return mode == AniketosTheme::AnimationMode::Rainbow
             ? tr("controller.animation.rainbow")
             : tr("vsh.animation.static");
}

std::string number(float value, int precision = 1) {
  char buffer[64];
  std::snprintf(buffer, sizeof(buffer), "%.*f", precision, value);
  return buffer;
}

std::string masked_serial(const std::string &serial) {
  return std::string(std::max<size_t>(serial.size(), 8), '*');
}

std::string short_kernel_build(const std::string &full) {
  const size_t slash = full.find('/');
  const size_t space = full.find(' ');
  if (slash == std::string::npos || space == std::string::npos ||
      slash > space)
    return full.substr(0, 24);
  std::string date = full.substr(space + 1);
  const size_t time_separator = date.rfind(' ');
  if (time_separator != std::string::npos &&
      date.find(':', time_separator) != std::string::npos)
    date.erase(time_separator);
  return full.substr(0, slash) + ", " + date;
}

std::string storage_amount(uint64_t part_bytes, uint64_t total_bytes) {
  char buffer[96];
  std::snprintf(buffer, sizeof(buffer), "%.1f / %.1f GB", part_bytes / 1e9,
                total_bytes / 1e9);
  return buffer;
}

std::string uptime_text(uint64_t seconds) {
  const unsigned long long days = seconds / 86400u;
  const unsigned long long hours = (seconds % 86400u) / 3600u;
  const unsigned long long minutes = (seconds % 3600u) / 60u;
  const unsigned long long secs = seconds % 60u;
  const char *hour_unit = tr("vsh.unit.hour_short");
  const char *minute_unit = tr("vsh.unit.minute_short");
  const char *second_unit = tr("vsh.unit.second_short");
  char buffer[64];
  if (days > 0)
    std::snprintf(buffer, sizeof(buffer), "%llu%s %02llu%s %02llu%s", days,
                  tr("vsh.unit.day_short"), hours, hour_unit, minutes,
                  minute_unit);
  else if (hours > 0)
    std::snprintf(buffer, sizeof(buffer), "%llu%s %02llu%s %02llu%s", hours,
                  hour_unit, minutes, minute_unit, secs, second_unit);
  else
    std::snprintf(buffer, sizeof(buffer), "%llu%s %02llu%s", minutes,
                  minute_unit, secs, second_unit);
  return buffer;
}
