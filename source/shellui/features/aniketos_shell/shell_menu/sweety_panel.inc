namespace SweetyPanel {
namespace Kit = AniketosUI::Kit;

constexpr const char *kPanelName = "id_anivsh_sweety";
constexpr size_t kRailMost = 11;

bool s_open = false;
uint64_t s_prebuild_generation = 0;
Kit::PuiBackend *s_kit = nullptr;
Sweety::Layout *s_layout = nullptr;
Sweety::Look s_look{};
uint32_t s_parent_handle = 0;
Sweety::View s_view{};
bool s_view_dirty = true;
uint64_t s_view_ms = 0;
int s_presses = 0;

const char *page_icon(Page page) {
  switch (page) {
  case Page::Main: return "iconid_ps5";
  case Page::ConsoleManagement: return "iconid_ps5";
  case Page::DateTime: return "iconid_date_time";
  case Page::DiscPlayer: return "iconid_control_play";
  case Page::Information: return "iconid_information";
  case Page::HiddenApps: return "iconid_games_and_apps";
  case Page::SystemTiles: return "iconid_ps5";
  case Page::Power: return "iconid_power";
  case Page::Fan: return "iconid_performance_advanced";
  case Page::PowerIndicator: return "iconid_power_options";
  case Page::Buzzer: return "iconid_notification";
  case Page::Controller: return "iconid_ps5_wireless_controller";
  case Page::ControllerLightBar: return "iconid_color_correction";
  case Page::ControllerLeds: return "iconid_game_controller_1";
  case Page::ControllerVibration: return "iconid_immersion";
  case Page::ControllerSpeaker: return "iconid_music";
  case Page::ControllerDs4: return "iconid_ps5_wireless_controller";
  case Page::HomeScreen: return "iconid_home";
  case Page::Folders: return "iconid_grid";
  case Page::FolderDetail: return "iconid_grid";
  case Page::FolderGame: return "iconid_games_and_apps";
  case Page::FolderAddGame: return "iconid_games_and_apps";
  case Page::HomeBackground:
  case Page::HomeBgVideo: return "iconid_image_and_video";
  case Page::HomeBgImage: return "iconid_photo";
  case Page::HomeBgEffects: return "iconid_av_transition_effect";
  case Page::HomeParticles: return "iconid_celebrate";
  case Page::ShellClock:
  case Page::ShellClockTime: return "iconid_date_time";
  case Page::ShellClockDate: return "iconid_grid";
  case Page::HomeTabs:
  case Page::HomeTabDetail:
  case Page::HomeTabIcon: return "iconid_list";
  case Page::ShellTiles:
  case Page::HomeTileShape: return "iconid_grid";
  case Page::HomeGameIcons: return "iconid_games_and_apps";
  case Page::HomeGameIconChange: return "iconid_customize_menu";
  case Page::HomeProfile:
  case Page::HomeAvatar: return "iconid_person";
  case Page::SystemCustomize: return "iconid_contrast";
  case Page::GlobalCustomization: return "iconid_color_correction";
  case Page::ShellBackground: return "iconid_photo";
  case Page::ShellOutline: return "iconid_av_crop";
  case Page::ShellUIPanels: return "iconid_control_center";
  case Page::IconColor: return "iconid_color_invert";
  case Page::SystemBranding: return "iconid_ps5";
  case Page::SystemFont: return "iconid_list";
  case Page::OSD:
  case Page::HomeScreenOSD:
  case Page::HomeScreenOSDSettings: return "iconid_overlay_display";
  case Page::PerformanceOSD: return "iconid_performance_advanced";
  case Page::Customize: return "iconid_customize_menu";
  case Page::MenuAppearance: return "iconid_color_correction";
  case Page::MenuText: return "iconid_list";
  case Page::ScalePosition: return "iconid_av_move_position";
  case Page::Keyboard: return "iconid_mouse_keyboard";
  case Page::Debug: return "iconid_build";
  case Page::Settings: return "iconid_settings";
  case Page::Services: return "iconid_network";
  }
  return "iconid_option";
}

Sweety::Look current_look() {
  constexpr int kWeights[] = {Kit::kLight, Kit::kNormal, Kit::kBold};
  return {light_menu_appearance(),
          g_settings.vsh_menu_scale,
          g_settings.vsh_menu_width,
          g_settings.vsh_text_size / 18.0f,
          kWeights[std::clamp(g_settings.vsh_font_weight, 0, 2)],
          AniketosTheme::CustomFont::Generation(),
          AniketosTheme::ToggleStyles::Current(),
          std::clamp(g_settings.vsh_menu_opacity, 0, 100) / 100.0f,
          std::clamp(g_settings.vsh_rail_curve, 0, 100) / 100.0f,
          std::clamp(g_settings.vsh_rail_size, 50, 150) / 100.0f,
          g_settings.vsh_menu_particles,
          std::clamp((g_settings.vsh_menu_particles_count + 5) / 10 * 10, 10,
                     100),
          std::clamp(g_settings.vsh_menu_particles_speed, 25, 200) / 100.0f,
          std::clamp(g_settings.vsh_menu_particles_style, 0,
                     std::max(0, HomeParticles::StyleCount() - 1))};
}

bool has_host() {
  return s_host != nullptr;
}

void teardown(bool managed = true) {
  if (managed) {
    if (s_kit)
      s_kit->Detach();
    if (s_host)
      remove_named(s_host, kPanelName);
  } else if (s_kit) {
    s_kit->Abandon();
  }
  delete s_kit;
  s_kit = nullptr;
  delete s_layout;
  s_layout = nullptr;
  if (s_parent_handle)
    mono_gchandle_free(s_parent_handle);
  s_parent_handle = 0;
}

bool build(bool open_now) {
  if (!s_host || !mono_gchandle_new)
    return false;
  for (int attempt = 0; attempt < 2; ++attempt) {
    remove_named(s_host, kPanelName);
    MonoObject *panel = create_panel(s_host, kPanelName);
    if (!panel)
      return false;
    s_parent_handle = mono_gchandle_new(panel, 0);
    panel_geometry(panel, 0.0f, 0.0f, s_viewport_width, s_viewport_height);
    panel_hide(panel);
    s_kit = new Kit::PuiBackend();
    s_layout = new Sweety::Layout();
    s_look = current_look();
    if (attempt != 0)
      s_look.toggle = 0;
    if (s_kit->Attach(panel, nullptr) &&
        s_layout->Create(*s_kit, s_look, open_now))
      return true;
    teardown();
  }
  return false;
}

void fail() {
  s_open = false;
  teardown();
  request_save();
}

void play(Kit::Sound sound) {
  if (s_kit)
    s_kit->Play(sound);
}

bool can_use_rail(const std::vector<Option> &main) {
  return !main.empty() && main.size() <= kRailMost &&
         std::all_of(main.begin(), main.end(), [](const Option &option) {
           return option.type == OptionType::Submenu;
         });
}

const char *option_icon(OptionId id) {
  switch (id) {
  case OptionId::GlobalThemeEnabled: return "iconid_color_correction";
  case OptionId::ColorGlobal: return "iconid_color_invert";
  case OptionId::GlobalThemeAnimation: return "iconid_av_transition_effect";
  case OptionId::GlobalThemeAnimationSpeed: return "iconid_control_center";
  case OptionId::LogoColorEnabled: return "iconid_color_correction";
  case OptionId::ColorLogo: return "iconid_contrast";
  case OptionId::MenuAppearanceSelector: return "iconid_customize_menu";
  case OptionId::OverlayEnabled: return "iconid_overlay_display";
  case OptionId::OverlayFps: return "iconid_performance_advanced";
  case OptionId::OverlayResolution: return "iconid_av_crop";
  case OptionId::OverlayCpu: return "iconid_grid";
  case OptionId::OverlaySoc: return "iconid_control_center";
  case OptionId::OverlayFan: return "iconid_power_options";
  case OptionId::OverlayRam: return "iconid_option";
  case OptionId::OverlayFreeRam: return "iconid_done_checked";
  case OptionId::OverlayStorage: return "iconid_list";
  case OptionId::OverlayFirmware: return "iconid_information";
  case OptionId::OverlayUptime: return "iconid_date_time";
  case OptionId::OverlayIp: return "iconid_network";
  case OptionId::OverlayRefresh: return "iconid_control_center";
  case OptionId::OverlayFpsPrecision: return "iconid_performance_advanced";
  case OptionId::OverlayTempUnit: return "iconid_contrast";
  case OptionId::OverlayMemoryUnit: return "iconid_list";
  case OptionId::OverlayTextSize: return "iconid_customize_menu";
  case OptionId::OverlayHorizontal: return "iconid_av_move_position";
  case OptionId::OverlayVertical: return "iconid_overlay_display";
  case OptionId::PerformanceOverlayEnabled: return "iconid_performance_advanced";
  case OptionId::PerformanceOverlayBackground: return "iconid_image_and_video";
  case OptionId::PerformanceOverlayAllCpuUsage: return "iconid_list";
  case OptionId::PerformanceOverlayPosition: return "iconid_av_move_position";
  case OptionId::PerformanceOverlayCpu: return "iconid_grid";
  case OptionId::PerformanceOverlayGpu: return "iconid_av_crop";
  case OptionId::PerformanceOverlayRam: return "iconid_option";
  case OptionId::PerformanceOverlayIp: return "iconid_network";
  case OptionId::PerformanceOverlayFps: return "iconid_control_center";
  case OptionId::PerformanceOverlayFan: return "iconid_power_options";
  case OptionId::RevealSerialNumber: return "iconid_information";
  case OptionId::BuzzerVolume: return "iconid_music";
  case OptionId::BuzzerShort: return "iconid_notification";
  case OptionId::BuzzerLong: return "iconid_control_center";
  case OptionId::BuzzerError: return "iconid_error_message_caution";
  case OptionId::PowerIndicatorColor: return "iconid_power_options";
  case OptionId::FanDynamic: return "iconid_performance_advanced";
  case OptionId::FanThreshold: return "iconid_contrast";
  case OptionId::ControllerRestore: return "iconid_done_checked";
  case OptionId::ControllerAnimationMode: return "iconid_av_transition_effect";
  case OptionId::ControllerAnimationStop: return "iconid_no_operation_allowed";
  case OptionId::ControllerLedAnimationMode: return "iconid_av_transition_effect";
  case OptionId::VibrationStrength: return "iconid_immersion";
  case OptionId::VibrationTest: return "iconid_control_play";
  case OptionId::VibrationStop: return "iconid_no_operation_allowed";
  case OptionId::PlayerLeds: return "iconid_game_controller_1";
  case OptionId::LightBrightness: return "iconid_contrast";
  case OptionId::LedRestore: return "iconid_done_checked";
  case OptionId::ShellBackgroundEnabled: return "iconid_image_and_video";
  case OptionId::ShellBackgroundForceHome: return "iconid_home";
  case OptionId::ShellBackgroundPs3Waves: return "iconid_grid";
  case OptionId::ColorBackground: return "iconid_color_correction";
  case OptionId::ColorGlow: return "iconid_color_invert";
  case OptionId::ShellGlowIntensity: return "iconid_contrast";
  case OptionId::ShellBackgroundAnimation: return "iconid_av_transition_effect";
  case OptionId::ShellBackgroundAnimationSpeed: return "iconid_control_center";
  case OptionId::ShellBackgroundParticles: return "iconid_celebrate";
  case OptionId::HomeVideoEnabled: return "iconid_image_and_video";
  case OptionId::HomeVideoRandom: return "iconid_av_transition_effect";
  case OptionId::HomeVideoInterval: return "iconid_control_center";
  case OptionId::HomeVideoFile: return "iconid_control_play";
  case OptionId::HomeVideoSound: return "iconid_music";
  case OptionId::HomeVideoVolume: return "iconid_contrast";
  case OptionId::HomeVideoRefresh: return "iconid_control_center";
  case OptionId::HomeImageEnabled: return "iconid_image_and_video";
  case OptionId::HomeImageRandom: return "iconid_av_transition_effect";
  case OptionId::HomeImageInterval: return "iconid_control_center";
  case OptionId::HomeImageFile: return "iconid_photo";
  case OptionId::HomeImageRefresh: return "iconid_control_center";
  case OptionId::HomeBackgroundFade: return "iconid_av_transition_effect";
  case OptionId::HomeBackgroundScope: return "iconid_home";
  case OptionId::HomeBackgroundDim: return "iconid_contrast";
  case OptionId::HomeBackgroundHaze: return "iconid_av_transition_effect";
  case OptionId::HomeBackgroundVignette: return "iconid_overlay_display";
  case OptionId::HomeBackgroundEdges: return "iconid_av_crop";
  case OptionId::HomeParticlesEnabled: return "iconid_celebrate";
  case OptionId::HomeParticlesStyle: return "iconid_av_transition_effect";
  case OptionId::HomeParticlesCount: return "iconid_list";
  case OptionId::HomeParticlesHue: return "iconid_color_correction";
  case OptionId::HomeParticlesSpeed: return "iconid_performance_advanced";
  case OptionId::ImportFiles: return "iconid_network";
  case OptionId::Faq: return "iconid_information";
  case OptionId::GlobalThemeReset:
  case OptionId::ShellOutlineReset:
  case OptionId::ShellUIPanelsReset:
  case OptionId::IconColorReset:
  case OptionId::SystemBrandingReset:
  case OptionId::MenuResetLook: return "iconid_settings";
  case OptionId::CustomFontRefresh: return "iconid_control_center";
  case OptionId::AccountAvatarEnabled: return "iconid_person";
  case OptionId::AccountAvatarFile: return "iconid_photo";
  case OptionId::AccountAvatarRefresh: return "iconid_control_center";
  case OptionId::CustomFontEnabled: return "iconid_customize_menu";
  case OptionId::CustomFontFile: return "iconid_list";
  case OptionId::PadSpeakerMirror: return "iconid_music";
  case OptionId::PadSpeakerVolume: return "iconid_contrast";
  case OptionId::DevkitOverlayInfo: return "iconid_build";
  case OptionId::DevkitOverlayExpired: return "iconid_error_message_caution";
  case OptionId::HomePresenceDot: return "iconid_done_checked";
  case OptionId::HomeTabOpenGames: return "iconid_games_and_apps";
  case OptionId::HomeTabOpenMedia: return "iconid_music";
  case OptionId::HomeTabOpenCustom: return "iconid_list";
  case OptionId::HomeTabRenameGames:
  case OptionId::HomeTabRenameMedia:
  case OptionId::HomeTabIconGames:
  case OptionId::HomeTabIconMedia:
  case OptionId::HomeTabCreate:
  case OptionId::HomeTabRename:
  case OptionId::HomeTabIcon: return "iconid_customize_menu";
  case OptionId::HomeTabRestoreDefaults: return "iconid_settings";
  case OptionId::HomeTabReset: return "iconid_settings";
  case OptionId::HomeTabIconNone: return "iconid_delete";
  case OptionId::HomeTabToggle: return "iconid_control_center";
  case OptionId::HomeTabDelete:
  case OptionId::HomeTabDeleteGames:
  case OptionId::HomeTabDeleteMedia: return "iconid_delete";
  case OptionId::HomeTabMoveLeft: return "iconid_av_move_position";
  case OptionId::HomeTabMoveRight: return "iconid_arrow_right";
  case OptionId::HomeHideApps: return "iconid_games_and_apps";
  case OptionId::HomeTilePsPlus:
  case OptionId::HomeTilePsStore:
  case OptionId::HomeTileDiscover:
  case OptionId::HomeTileAllApps:
  case OptionId::HomeTileWelcome:
  case OptionId::HomeTileLiveTv:
    return "iconid_ps5";
  case OptionId::HiddenAppShow: return "iconid_control_play";
  case OptionId::HiddenAppsShowAll: return "iconid_done_checked";
  case OptionId::OskGlyphKey: return "iconid_option";
  case OptionId::OskEmoji: return "iconid_celebrate";
  case OptionId::MouseControl: return "iconid_mouse_keyboard";
  case OptionId::ShellToggleStyle: return "iconid_option";
  case OptionId::HenButtonIcon: return "iconid_ps5";
  case OptionId::ShellTilesCircular: return "iconid_grid";
  case OptionId::ShellTilesShape: return "iconid_grid";
  case OptionId::ShellTilesCornerRadius: return "iconid_av_crop";
  case OptionId::GameIconsEnabled: return "iconid_games_and_apps";
  case OptionId::GameIconGame: return "iconid_games_and_apps";
  case OptionId::GameIconFile: return "iconid_photo";
  case OptionId::GameIconRemove: return "iconid_delete";
  case OptionId::ShellTilesOutlineEnabled: return "iconid_av_crop";
  case OptionId::ShellTilesOutlineSyncBackground: return "iconid_image_and_video";
  case OptionId::ShellTilesOutlineAnimation: return "iconid_av_transition_effect";
  case OptionId::ShellTilesOutlineAnimationSpeed: return "iconid_performance_advanced";
  case OptionId::ShellClockEnabled: return "iconid_date_time";
  case OptionId::ShellClockReset: return "iconid_done_checked";
  case OptionId::ShellClockHourFormat: return "iconid_date_time";
  case OptionId::ShellClockSeconds: return "iconid_control_center";
  case OptionId::ShellClockTimeFontSize: return "iconid_customize_menu";
  case OptionId::ShellClockDate: return "iconid_date_time";
  case OptionId::ShellClockDateOrder: return "iconid_list";
  case OptionId::ShellClockMonthStyle: return "iconid_grid";
  case OptionId::ShellClockWeekdayStyle: return "iconid_information";
  case OptionId::ShellClockYear: return "iconid_done_checked";
  case OptionId::ShellClockDateSeparator: return "iconid_option";
  case OptionId::ShellClockDateFontSize: return "iconid_customize_menu";
  case OptionId::ShellClockDateSpacing: return "iconid_av_move_position";
  case OptionId::ShellUIPanelsEnabled: return "iconid_control_center";
  case OptionId::ColorPanels: return "iconid_color_correction";
  case OptionId::ShellUIPanelsStrength: return "iconid_contrast";
  case OptionId::ShellUIPanelsOpacity: return "iconid_overlay_display";
  case OptionId::ShellUIPanelsAnimation: return "iconid_av_transition_effect";
  case OptionId::ShellUIPanelsAnimationSpeed: return "iconid_performance_advanced";
  case OptionId::IconColorEnabled: return "iconid_color_invert";
  case OptionId::ColorIcon: return "iconid_color_correction";
  case OptionId::IconColorAnimation: return "iconid_av_transition_effect";
  case OptionId::IconColorAnimationSpeed: return "iconid_performance_advanced";
  case OptionId::ShellRestoreOriginal: return "iconid_settings";
  case OptionId::MenuControls: return "iconid_ps5_wireless_controller";
  case OptionId::CustomizationEnabled: return "iconid_settings";
  case OptionId::ResetConfig: return "iconid_control_center";
  case OptionId::ColorController: return "iconid_color_correction";
  case OptionId::ColorController2: return "iconid_color_invert";
  case OptionId::ColorClockTime: return "iconid_color_correction";
  case OptionId::ColorClockDate: return "iconid_color_invert";
  case OptionId::ColorOutline: return "iconid_color_correction";
  case OptionId::ColorMenuRight: return "iconid_color_correction";
  case OptionId::MenuMove: return "iconid_av_move_position";
  case OptionId::MenuPosition: return "iconid_av_move_position";
  case OptionId::MenuRailMove: return "iconid_av_move_position";
  case OptionId::MenuRailPosition: return "iconid_av_move_position";
  case OptionId::MenuResetPosition: return "iconid_home";
  case OptionId::MenuScale: return "iconid_av_crop";
  case OptionId::MenuWidth: return "iconid_grid";
  case OptionId::MenuTextSize: return "iconid_list";
  case OptionId::MenuFontWeight: return "iconid_option";
  case OptionId::MenuParticles:
  case OptionId::MenuParticlesCount: return "iconid_celebrate";
  case OptionId::MenuParticlesStyle: return "iconid_image_and_video";
  case OptionId::MenuParticlesSpeed: return "iconid_performance_advanced";
  case OptionId::FolderNew: return "iconid_games_and_apps";
  case OptionId::FolderRename: return "iconid_customize_menu";
  case OptionId::FolderDelete: return "iconid_no_operation_allowed";
  case OptionId::FolderMoveUp:
  case OptionId::FolderMoveDown:
  case OptionId::FolderGameMoveUp:
  case OptionId::FolderGameMoveDown: return "iconid_av_move_position";
  case OptionId::FolderAddGames:
  case OptionId::FolderAddTitle: return "iconid_games_and_apps";
  case OptionId::FolderRemoveTitle: return "iconid_no_operation_allowed";
  case OptionId::HomeTabStockMoveLeft:
  case OptionId::HomeTabStockMoveRight: return "iconid_av_move_position";
  case OptionId::MenuColorAnimation: return "iconid_av_transition_effect";
  case OptionId::MenuColorAnimationSpeed: return "iconid_performance_advanced";
  case OptionId::RefreshHome: return "iconid_home";
  case OptionId::RestartShell: return "iconid_power";
  case OptionId::RestMode: return "iconid_control_center";
  case OptionId::RebootConsole: return "iconid_av_transition_effect";
  case OptionId::PowerOff: return "iconid_power";
  case OptionId::UnloadStack: return "iconid_no_operation_allowed";
  case OptionId::Ds4InPs5Games: return "iconid_game_controller_1";
  case OptionId::DateTimeUpdate: return "iconid_date_time";
  case OptionId::DateTimeSource: return "iconid_list";
  case OptionId::DateTimeAuto: return "iconid_date_time";
  case OptionId::DiscClosePlayer: return "iconid_control_center";
  case OptionId::DiscEject: return "iconid_control_play";
  case OptionId::ServiceWeb:
  case OptionId::ServiceSh:
  case OptionId::ServiceGdb:
  case OptionId::ServiceRpc:
  case OptionId::ServiceFtp:
  case OptionId::ServiceKlog: return "iconid_network";
  case OptionId::MountExternalDrives: return "iconid_list";
  default: return nullptr;
  }
}

Sweety::Row row_of(const Option &option) {
  using Sweety::RowKind;
  Sweety::Row row;
  row.title = option.title;
  row.value = option.value;
  if (option.type == OptionType::Separator) {
    row.kind = RowKind::Separator;
    return row;
  }
  const char *icon = option_icon(option.id);
  switch (option.type) {
  case OptionType::Submenu:
    row.kind = RowKind::Page;
    if (!icon)
      icon = page_icon(option.target);
    break;
  case OptionType::Toggle:
    row.kind = RowKind::Toggle;
    row.on = option.value == "1";
    break;
  case OptionType::SliderInt:
  case OptionType::SliderFloat: {
    row.kind = RowKind::Slider;
    const float low = option.type == OptionType::SliderInt
                          ? static_cast<float>(option.minimum_i)
                          : option.minimum_f;
    const float high = option.type == OptionType::SliderInt
                           ? static_cast<float>(option.maximum_i)
                           : option.maximum_f;
    row.fraction = high > low ? (option_slider_number(option) - low) /
                                    (high - low)
                              : 0.0f;
    if (option.id == OptionId::MenuFontWeight) {
      static constexpr const char *kWeights[] = {
          "vsh.clock.font_light", "vsh.clock.font_regular",
          "vsh.clock.font_bold"};
      row.value = tr(kWeights[std::clamp(g_settings.vsh_font_weight, 0, 2)]);
    }
    break;
  }
  case OptionType::Strings:
    row.kind = RowKind::Choice;
    break;
  case OptionType::Value:
    row.kind = RowKind::Reading;
    row.fraction = Sweety::ReadingShare(option.value);
    break;
  case OptionType::ColorSlider: {
    row.kind = RowKind::Colour;
    const AniketosTheme::RGB colour = color_of(option.id);
    row.swatch = {colour.r, colour.g, colour.b};
    row.fraction = option.maximum_i > 0
                       ? static_cast<float>(std::atoi(option.value.c_str())) /
                             static_cast<float>(option.maximum_i)
                       : 0.0f;
    row.value.clear();
    break;
  }
  default:
    row.kind = RowKind::Action;
    break;
  }
  if (option.id == OptionId::ImportFiles || option.id == OptionId::Faq)
    row.kind = RowKind::Shortcut;
  if (!icon) {
    if (option.type == OptionType::Value) {
      static constexpr const char *kReadingIcons[] = {
          "iconid_information", "iconid_list", "iconid_option",
          "iconid_settings", "iconid_control_center", "iconid_grid",
          "iconid_photo", "iconid_date_time", "iconid_home",
          "iconid_network", "iconid_person", "iconid_power"};
      uint32_t hash = 2166136261u;
      for (const unsigned char ch : option.title) {
        hash ^= ch;
        hash *= 16777619u;
      }
      icon = kReadingIcons[hash % (sizeof(kReadingIcons) / sizeof(kReadingIcons[0]))];
    } else {
      icon = "iconid_option";
    }
  }
  row.icon = Kit::Icon(icon);
  if (option.id == OptionId::ColorIcon) {
    const AniketosTheme::RGB colour = color_of(option.id);
    row.tint_icon = true;
    row.icon_color = {colour.r, colour.g, colour.b};
  }
  return row;
}

const char *where_key_for(Page page) {
  switch (page) {
  case Page::HomeBgVideo: return "vsh.home_video.folder";
  case Page::HomeBgImage: return "vsh.home_image.folder";
  case Page::HomeParticles: return "vsh.home_particles.folder";
  case Page::HomeGameIconChange: return "vsh.game_icons.folder";
  case Page::HomeProfile:
  case Page::HomeAvatar: return "vsh.account_avatar.folder";
  case Page::SystemFont: return "vsh.font.folder";
  default: break;
  }
  return "vsh.home_video.folder";
}

const char *types_key_for(Page page) {
  switch (page) {
  case Page::HomeBgVideo: return "vsh.home_video.type_supported";
  case Page::HomeBgImage: return "vsh.home_image.type_supported";
  case Page::HomeParticles: return "vsh.home_particles.type_supported";
  case Page::HomeGameIconChange: return "vsh.game_icons.type_supported";
  case Page::HomeProfile:
  case Page::HomeAvatar: return "vsh.account_avatar.type_supported";
  case Page::SystemFont: return "vsh.font.type_supported";
  default: break;
  }
  return "vsh.home_video.type_supported";
}

void make_view() {
  Sweety::View view;
  const std::vector<Option> main = build_page(Page::Main);
  const bool has_rail = can_use_rail(main);
  if (has_rail)
    for (const Option &option : main)
      view.rail.push_back(Kit::Icon(page_icon(option.target)));
  PageState &state = s_stack.back();
  const Page page = state.page;
  const std::vector<Option> options = build_page(page);
  ensure_selection(state, options);
  view.focus = options.empty() ? -1 : static_cast<int>(state.selected);
  if (has_rail && s_stack.size() > 1 && s_stack.front().page == Page::Main)
    view.rail_at = static_cast<int>(s_stack.front().selected);
  view.title = page_title(page);
  view.icon = Kit::Icon(page_icon(page));
  view.depth = static_cast<int>(s_stack.size());
  const bool rail_area = has_rail && s_stack.size() == 2;
  view.page = static_cast<uint32_t>(page) |
              static_cast<uint32_t>(rail_area ? 2 : s_stack.size()) << 8 |
              (page == Page::HomeTabDetail
                   ? static_cast<uint32_t>(s_home_tab_detail.slot + 1) << 16
                   : 0u);
  for (const Option &option : options)
    view.rows.push_back(row_of(option));
  view.media = SweetyMedia::PreviewFor(page, options, view.focus);
  if (s_big_qr) {
    if (view.focus >= 0 && view.focus < static_cast<int>(options.size()) &&
        options[static_cast<size_t>(view.focus)].id == OptionId::ImportFiles &&
        view.media.kind == Sweety::PreviewKind::Qr && view.media.qr_on &&
        !view.media.picture.empty()) {
      view.big_qr = view.media.picture;
      view.big_qr_title = view.media.detail;
    } else {
      s_big_qr = false;
    }
  }
  if (s_big_help) {
    if (view.focus >= 0 && view.focus < static_cast<int>(options.size()) &&
        options[static_cast<size_t>(view.focus)].id == OptionId::Faq) {
      const Option &option = options[static_cast<size_t>(view.focus)];
      const size_t cut = option.external_key.find('\n');
      view.big_info_title = option.title;
      view.big_info_head[0] = tr(where_key_for(page));
      view.big_info_text[0] = option.external_key.substr(0, cut);
      view.big_info_head[1] = tr(types_key_for(page));
      view.big_info_text[1] =
          cut == std::string::npos ? std::string() : option.external_key.substr(cut + 1);
      view.media = {};
    } else {
      s_big_help = false;
    }
  }
  view.sections[Sweety::kPages] = tr("vsh.sweety.sec_pages");
  view.sections[Sweety::kSettings] = tr("vsh.sweety.sec_settings");
  view.sections[Sweety::kActions] = tr("vsh.sweety.sec_actions");
  view.sections[Sweety::kReadings] = tr("vsh.common.status");
  view.sections[Sweety::kShortcuts] = tr("vsh.sweety.sec_quick");
  const Color accent = accent_color(1.0f);
  view.accent = {accent.r, accent.g, accent.b};
  view.x = g_settings.vsh_menu_x * kReferenceWidth / s_viewport_width;
  view.y = g_settings.vsh_menu_y * kReferenceHeight / s_viewport_height;
  view.rail_side = std::clamp(g_settings.vsh_rail_position, 0, 4);
  view.rail_horizontal = g_settings.vsh_rail_horizontal;
  view.rail_x = g_settings.vsh_rail_x * kReferenceWidth / s_viewport_width;
  view.rail_y = g_settings.vsh_rail_y * kReferenceHeight / s_viewport_height;
  view.presses = s_presses;
  s_view = std::move(view);
}

void Refresh() {
  s_view_dirty = true;
}

bool Show() {
  if (!has_host())
    return false;
  if (s_open)
    return true;
  if (s_save_pending)
    (void)flush_save();
  (void)LoadSettings();
  if (s_stack.empty())
    s_stack.push_back(PageState{});
  if (s_stack.size() == 1) {
    const std::vector<Option> main = build_page(Page::Main);
    ensure_selection(s_stack.back(), main);
    if (!main.empty()) {
      PageState area;
      area.page = main[s_stack.back().selected].target;
      s_stack.push_back(area);
    }
  }
  reset_page_selection(s_stack.back());
  if (!s_kit && !build(false))
    return false;
  s_open = true;
  s_big_qr = false;
  s_big_help = false;
  s_view_dirty = true;
  play(Kit::Sound::OpenPanel);
  return true;
}

void Hide() {
  if (!s_open)
    return;
  s_open = false;
  s_big_qr = false;
  s_big_help = false;
  play(Kit::Sound::ClosePanel);
  (void)flush_save();
}

void Release(bool managed) {
  if (s_open || s_save_pending)
    (void)flush_save();
  s_open = false;
  s_big_qr = false;
  s_big_help = false;
  teardown(managed);
}

void enter(const Option &option) {
  s_big_qr = false;
  s_big_help = false;
  if (option.target == Page::HomeTabDetail)
    remember_tab_detail(option);
  if (option.target == Page::FolderDetail) {
    s_folder_detail_index = static_cast<int>(option.payload);
    s_folder_game_index = -1;
  }
  if (option.target == Page::FolderGame)
    s_folder_game_index = static_cast<int>(option.payload);
  PageState next{};
  next.page = option.target;
  s_stack.push_back(next);
  play(Kit::Sound::Decide);
}

void back() {
  s_big_qr = false;
  s_big_help = false;
  if (s_stack.size() > 2) {
    s_stack.pop_back();
    play(Kit::Sound::Cancel);
    return;
  }
  ShellMenu::Hide();
}

void press(const Option &option) {
  ++s_presses;
  switch (option.type) {
  case OptionType::Submenu:
    enter(option);
    return;
  case OptionType::Value:
  case OptionType::Separator:
    return;
  case OptionType::Toggle:
    play(option.value == "1" ? Kit::Sound::SwitchOff : Kit::Sound::SwitchOn);
    activate(option);
    return;
  default:
    play(Kit::Sound::Decide);
    if (needs_action_confirmation(option.id)) {
      request_action_confirmation(option);
      return;
    }
    activate(option);
    return;
  }
}

void switch_tab(int direction, const std::vector<Option> &main) {
  s_big_qr = false;
  s_big_help = false;
  const int count = static_cast<int>(main.size());
  if (!count)
    return;
  size_t current = 0;
  if (s_stack.size() <= 1) {
    ensure_selection(s_stack.front(), main);
    current = s_stack.front().selected;
  } else {
    for (size_t i = 0; i < main.size(); ++i)
      if (main[i].target == s_stack[1].page) {
        current = i;
        break;
      }
  }
  const int next_index =
      (static_cast<int>(current) + direction + count) % count;
  const Page target = main[static_cast<size_t>(next_index)].target;
  s_stack.resize(1);
  reset_page_selection(s_stack.front());
  commit_selection(s_stack.front(), main, static_cast<size_t>(next_index));
  PageState area;
  area.page = target;
  s_stack.push_back(area);
  play(Kit::Sound::FocusMove);
}

void HandleInput(uint32_t down) {
  if (!s_open || s_stack.empty())
    return;
  s_view_dirty = true;
  if (s_big_qr || s_big_help) {
    s_big_qr = false;
    s_big_help = false;
    play(Kit::Sound::Cancel);
    return;
  }
  PageState &state = s_stack.back();
  if (down & (L1 | R1)) {
    const std::vector<Option> main = build_page(Page::Main);
    switch_tab((down & L1) ? -1 : 1, main);
    return;
  }
  const std::vector<Option> options = build_page(state.page);
  ensure_selection(state, options);
  if (options.empty()) {
    if (down & (Circle | Left))
      back();
    return;
  }
  const size_t before = state.selected;
  const auto step_row = [&](size_t from, int direction) {
    size_t at = from;
    while (true) {
      if (direction < 0) {
        if (at == 0)
          return from;
        --at;
      } else {
        if (at + 1 >= options.size())
          return from;
        ++at;
      }
      if (options[at].type != OptionType::Separator)
        return at;
    }
  };
  if (down & Up)
    commit_selection(state, options, step_row(state.selected, -1));
  if (down & Down)
    commit_selection(state, options, step_row(state.selected, 1));
  if (state.selected != before) {
    play(Kit::Sound::FocusMove);
  }
  const Option selected = options[state.selected];
  const bool slider = selected.type == OptionType::SliderInt ||
                      selected.type == OptionType::SliderFloat ||
                      selected.type == OptionType::ColorSlider;
  const bool adjustable = slider || selected.type == OptionType::Strings;
  if (adjustable && (down & (Left | Right))) {
    ++s_presses;
    play(slider ? Kit::Sound::Slider : Kit::Sound::FocusMove);
    change_option(selected, (down & Left) ? -1 : 1);
  }
  if (down & Cross)
    press(selected);
  if ((down & Square) && selected.type == OptionType::ColorSlider) {
    ColorMode &mode = color_mode(selected.id);
    mode = static_cast<ColorMode>((static_cast<int>(mode) + 1) %
                                  static_cast<int>(ColorMode::Count));
    play(Kit::Sound::Decide);
  }
  if (down & Circle)
    back();
}

bool RailReferencePosition(float &x, float &y) {
  return s_layout && s_layout->RailCenter(x, y);
}

void Tick() {
  if (!s_kit) {
    if (!s_host || s_open)
      return;
    if (s_host_generation != s_prebuild_generation) {
      s_prebuild_generation = s_host_generation;
      if (!build(false))
        return;
      s_view_dirty = true;
    }
    if (!s_kit)
      return;
  }
  const Sweety::Look next_look = current_look();
  if (!Sweety::SameLook(next_look, s_look)) {
    Sweety::Look without_toggle = next_look;
    without_toggle.toggle = s_look.toggle;
    const bool toggle_style_only = Sweety::SameLook(without_toggle, s_look);
    const bool waiting_for_style = s_open && toggle_style_only;
    const bool closing = !s_open && !s_layout->Closed();
    if (!waiting_for_style && !closing) {
      teardown();
      if (!build(s_open)) {
        fail();
        return;
      }
      s_view_dirty = true;
    }
  }
  if (!s_open && s_layout->Closed())
    return;
  const uint64_t now = MonotonicMs();
  const bool live_page = !s_stack.empty() &&
                         (s_stack.back().page == Page::Fan ||
                          s_stack.back().page == Page::Information);
  if (s_open && !s_stack.empty() &&
      (s_view_dirty || now - s_view_ms >= (live_page ? 250u : 1000u))) {
    make_view();
    s_view_dirty = false;
    s_view_ms = now;
  } else {
    const Color accent = accent_color(1.0f);
    s_view.accent = {accent.r, accent.g, accent.b};
  }
  const float view_x = g_settings.vsh_menu_x * kReferenceWidth / s_viewport_width;
  const float view_y = g_settings.vsh_menu_y * kReferenceHeight / s_viewport_height;
  if (s_view.x != view_x || s_view.y != view_y) {
    s_view.x = view_x;
    s_view.y = view_y;
  }
  s_view.rail_side = std::clamp(g_settings.vsh_rail_position, 0, 4);
  s_view.rail_horizontal = g_settings.vsh_rail_horizontal;
  s_view.rail_x = g_settings.vsh_rail_x * kReferenceWidth / s_viewport_width;
  s_view.rail_y = g_settings.vsh_rail_y * kReferenceHeight / s_viewport_height;
  s_layout->Frame(*s_kit, s_view, s_open, now * 1000);
  if (!s_kit->Ok()) {
    fail();
    return;
  }
}

}
