namespace {

struct RemotePageName {
  const char *name;
  Page page;
};

constexpr RemotePageName kRemotePages[] = {
    {"root", Page::Main},
    {"console", Page::ConsoleManagement},
    {"datetime", Page::DateTime},
    {"disc_player", Page::DiscPlayer},
    {"information", Page::Information},
    {"hidden_apps", Page::HiddenApps},
    {"system_tiles", Page::SystemTiles},
    {"power", Page::Power},
    {"fan", Page::Fan},
    {"power_indicator", Page::PowerIndicator},
    {"buzzer", Page::Buzzer},
    {"controller", Page::Controller},
    {"controller_lightbar", Page::ControllerLightBar},
    {"controller_leds", Page::ControllerLeds},
    {"controller_vibration", Page::ControllerVibration},
    {"controller_speaker", Page::ControllerSpeaker},
    {"controller_ds4", Page::ControllerDs4},
    {"home", Page::HomeScreen},
    {"folders", Page::Folders},
    {"folder_detail", Page::FolderDetail},
    {"folder_game", Page::FolderGame},
    {"folder_add_game", Page::FolderAddGame},
    {"home_background", Page::HomeBackground},
    {"home_bg_video", Page::HomeBgVideo},
    {"home_bg_image", Page::HomeBgImage},
    {"home_bg_effects", Page::HomeBgEffects},
    {"home_particles", Page::HomeParticles},
    {"clock", Page::ShellClock},
    {"clock_time", Page::ShellClockTime},
    {"clock_date", Page::ShellClockDate},
    {"home_tabs", Page::HomeTabs},
    {"home_tab_detail", Page::HomeTabDetail},
    {"home_tab_icon", Page::HomeTabIcon},
    {"tiles", Page::ShellTiles},
    {"tile_shape", Page::HomeTileShape},
    {"game_icons", Page::HomeGameIcons},
    {"game_icon_change", Page::HomeGameIconChange},
    {"home_profile", Page::HomeProfile},
    {"home_avatar", Page::HomeAvatar},
    {"system_look", Page::SystemCustomize},
    {"global_theme", Page::GlobalCustomization},
    {"system_background", Page::ShellBackground},
    {"outlines", Page::ShellOutline},
    {"panels", Page::ShellUIPanels},
    {"icon_color", Page::IconColor},
    {"branding", Page::SystemBranding},
    {"font", Page::SystemFont},
    {"overlays", Page::OSD},
    {"home_osd", Page::HomeScreenOSD},
    {"home_osd_settings", Page::HomeScreenOSDSettings},
    {"performance_osd", Page::PerformanceOSD},
    {"menu_look", Page::Customize},
    {"menu_appearance", Page::MenuAppearance},
    {"menu_text", Page::MenuText},
    {"size_position", Page::ScalePosition},
    {"keyboard", Page::Keyboard},
    {"debug", Page::Debug},
    {"settings", Page::Settings},
    {"services", Page::Services},
};
static_assert(std::size(kRemotePages) == static_cast<size_t>(Page::Services) + 1,
              "every page has a remote name");

struct RemotePageRequest {
  Page page = Page::Main;
  HomeTabDetailState tab{};
  bool tab_specified = false;
  int folder = -1;
  int game = -1;
  bool folder_specified = false;
  bool game_specified = false;
};

bool parse_small_index(const std::string &text, int *out) {
  if (text.empty() || text.size() > 4)
    return false;
  int value = 0;
  for (char c : text) {
    if (c < '0' || c > '9')
      return false;
    value = value * 10 + (c - '0');
  }
  if (out)
    *out = value;
  return true;
}

bool parse_tab_suffix(const std::string &tab, HomeTabDetailState &out) {
  if (tab == "games" || tab == "media") {
    out.kind = tab == "games" ? HomeTabDetailKind::Games
                              : HomeTabDetailKind::Media;
    out.slot = 0;
    return true;
  }
  if (tab.size() != 1 || tab[0] < '0' ||
      tab[0] >= '0' + HomeTabsStore::kMaxCustomTabs)
    return false;
  out.kind = HomeTabDetailKind::Custom;
  out.slot = tab[0] - '0';
  return true;
}

bool parse_remote_page(const std::string &text, RemotePageRequest &out) {
  out = RemotePageRequest{};
  const size_t dot = text.find('.');
  const bool has_suffix = dot != std::string::npos;
  const std::string name = has_suffix ? text.substr(0, dot) : text;
  const std::string suffix =
      has_suffix ? text.substr(dot + 1) : std::string();
  if (has_suffix && suffix.empty())
    return false;
  if (name.empty() || name == "main") {
    out.page = Page::Main;
    return suffix.empty();
  }
  for (const RemotePageName &entry : kRemotePages) {
    if (name != entry.name)
      continue;
    out.page = entry.page;
    if (entry.page == Page::FolderDetail ||
        entry.page == Page::FolderAddGame) {
      if (!parse_small_index(suffix, &out.folder))
        return false;
      out.folder_specified = true;
      return true;
    }
    if (entry.page == Page::FolderGame) {
      const size_t separator = suffix.find('.');
      if (separator == std::string::npos ||
          !parse_small_index(suffix.substr(0, separator), &out.folder) ||
          !parse_small_index(suffix.substr(separator + 1), &out.game))
        return false;
      out.folder_specified = true;
      out.game_specified = true;
      return true;
    }
    const bool accepts_tab =
        entry.page == Page::HomeTabDetail || entry.page == Page::HomeTabIcon;
    if (!accepts_tab)
      return suffix.empty();
    if (suffix.empty())
      return false;
    if (!parse_tab_suffix(suffix, out.tab))
      return false;
    out.tab_specified = true;
    return true;
  }
  return false;
}

const char *remote_page_name(Page page) {
  return kRemotePages[static_cast<size_t>(page)].name;
}

std::string tab_suffix(const HomeTabDetailState &tab) {
  if (tab.kind == HomeTabDetailKind::Games)
    return ".games";
  if (tab.kind == HomeTabDetailKind::Media)
    return ".media";
  return "." + std::to_string(tab.slot);
}

std::string remote_target(const Option &option) {
  const std::string name = remote_page_name(option.target);
  if (option.target == Page::HomeTabDetail) {
    switch (option.id) {
    case OptionId::HomeTabOpenGames:
      return name + ".games";
    case OptionId::HomeTabOpenMedia:
      return name + ".media";
    default:
      return name + "." + std::to_string(option.payload);
    }
  }
  if (option.target == Page::HomeTabIcon)
    return name + tab_suffix(s_home_tab_detail);
  if (option.target == Page::FolderDetail)
    return name + "." + std::to_string(option.payload);
  if (option.target == Page::FolderGame)
    return name + "." + std::to_string(s_folder_detail_index) + "." +
           std::to_string(option.payload);
  return name;
}

std::string remote_row_key(const Option &option) {
  std::string key = std::to_string(static_cast<int>(option.id));
  if (option.payload)
    key += "." + std::to_string(option.payload);
  if (!option.external_key.empty())
    key += "." + option.external_key;
  return key;
}

class RemoteView {
public:
  explicit RemoteView(const RemotePageRequest &request)
      : tab_(s_home_tab_detail), serial_(s_show_serial),
        remote_view_(s_remote_view), visible_(s_home_tab_visible),
        folder_(s_folder_detail_index), game_(s_folder_game_index) {
    if (request.tab_specified)
      s_home_tab_detail = request.tab;
    if (request.folder_specified)
      s_folder_detail_index = request.folder;
    if (request.game_specified)
      s_folder_game_index = request.game;
    s_show_serial = false;
    s_remote_view = true;
  }
  ~RemoteView() {
    s_home_tab_detail = tab_;
    s_show_serial = serial_;
    s_remote_view = remote_view_;
    s_home_tab_visible = visible_;
    s_folder_detail_index = folder_;
    s_folder_game_index = game_;
  }

private:
  HomeTabDetailState tab_;
  bool serial_;
  bool remote_view_;
  bool visible_;
  int folder_;
  int game_;
};

enum class RemoteRowFlag { None, Trusted, Danger, Reveal, Identity, Disconnects };

RemoteRowFlag remote_flag(const Option &option) {
  switch (option.id) {
  case OptionId::RevealSerialNumber:
    return RemoteRowFlag::Identity;
  case OptionId::HomeTabDelete:
  case OptionId::HomeTabDeleteGames:
  case OptionId::HomeTabDeleteMedia:
  case OptionId::FolderDelete:
    return RemoteRowFlag::Danger;
  case OptionId::DevkitOverlayInfo:
    return g_settings.devkit_overlay_info ? RemoteRowFlag::None
                                          : RemoteRowFlag::Reveal;
  case OptionId::RestMode:
  case OptionId::RebootConsole:
  case OptionId::PowerOff:
  case OptionId::RestartShell:
  case OptionId::UnloadStack:
    return RemoteRowFlag::Disconnects;
  case OptionId::ResetConfig:
    return RemoteRowFlag::Danger;
  case OptionId::ShellTilesCircular:
  case OptionId::GameIconsEnabled:
  case OptionId::HomeHideApps:
  case OptionId::HomeTilePsPlus:
  case OptionId::HomeTilePsStore:
  case OptionId::HomeTileDiscover:
  case OptionId::HomeTileAllApps:
  case OptionId::HomeTileWelcome:
  case OptionId::HomeTileLiveTv:
  case OptionId::ShellTilesCornerRadius:
  case OptionId::HenButtonIcon:
  case OptionId::LogoColorEnabled:
  case OptionId::ColorLogo:
  case OptionId::HomePresenceDot:
  case OptionId::RefreshHome:
  case OptionId::HiddenAppShow:
  case OptionId::HiddenAppsShowAll:
  case OptionId::HomeTabToggle:
  case OptionId::HomeTabMoveLeft:
  case OptionId::HomeTabMoveRight:
  case OptionId::HomeTabRestoreDefaults:
  case OptionId::HomeTabStockMoveLeft:
  case OptionId::HomeTabStockMoveRight:
  case OptionId::ServiceWeb:
  case OptionId::ServiceSh:
  case OptionId::ServiceGdb:
  case OptionId::ServiceRpc:
  case OptionId::ServiceFtp:
  case OptionId::ServiceKlog:
  case OptionId::MountExternalDrives:
  case OptionId::CustomizationEnabled:
  case OptionId::HomeTabCreate:
  case OptionId::HomeTabRename:
  case OptionId::HomeTabIcon:
  case OptionId::HomeTabRenameGames:
  case OptionId::HomeTabRenameMedia:
  case OptionId::HomeTabIconGames:
  case OptionId::HomeTabIconMedia:
  case OptionId::HomeTabIconNone:
  case OptionId::HomeTabReset:
  case OptionId::HomeBackgroundScope:
  case OptionId::ShellTilesShape:
  case OptionId::ShellClockReset:
  case OptionId::GameIconGame:
  case OptionId::GameIconFile:
  case OptionId::GameIconRemove:
  case OptionId::FolderNew:
  case OptionId::FolderRename:
  case OptionId::FolderMoveUp:
  case OptionId::FolderMoveDown:
  case OptionId::FolderAddGames:
  case OptionId::FolderAddTitle:
  case OptionId::FolderRemoveTitle:
  case OptionId::FolderGameMoveUp:
  case OptionId::FolderGameMoveDown:
    return RemoteRowFlag::Trusted;
  default:
    return RemoteRowFlag::None;
  }
}

const char *remote_input(OptionId id) {
  switch (id) {
  case OptionId::FolderNew:
  case OptionId::FolderRename:
  case OptionId::HomeTabCreate:
  case OptionId::HomeTabRename:
  case OptionId::HomeTabRenameGames:
  case OptionId::HomeTabRenameMedia:
    return "name";
  case OptionId::HomeTabIcon:
  case OptionId::HomeTabIconGames:
  case OptionId::HomeTabIconMedia:
    return "icon";
  default:
    return nullptr;
  }
}

std::string remote_input_text(const Option &option) {
  const int slot = static_cast<int>(option.payload);
  switch (option.id) {
  case OptionId::FolderRename: {
    const std::vector<FolderSummary> folders = folder_list();
    if (slot >= 0 && static_cast<size_t>(slot) < folders.size())
      return folders[static_cast<size_t>(slot)].name;
    return {};
  }
  case OptionId::HomeTabRename:
    return HomeTabsStore::SlotName(slot);
  case OptionId::HomeTabIcon:
    return HomeTabsStore::SlotIcon(slot);
  case OptionId::HomeTabRenameGames:
    return HomeTabs::TabName(HomeTabs::StockTab::Games);
  case OptionId::HomeTabRenameMedia:
    return HomeTabs::TabName(HomeTabs::StockTab::Media);
  case OptionId::HomeTabIconGames:
    return HomeTabs::StockIcon(HomeTabs::StockTab::Games);
  case OptionId::HomeTabIconMedia:
    return HomeTabs::StockIcon(HomeTabs::StockTab::Media);
  default:
    return {};
  }
}

bool remote_folder(const Option &option, const std::string &text,
                   std::string &error) {
  const int index = static_cast<int>(option.payload);
  bool done = false;
  switch (option.id) {
  case OptionId::FolderNew:
    done = folder_create_named(text);
    error = "row_gone";
    break;
  case OptionId::FolderRename:
    done = folder_rename_index(index, text);
    error = "row_gone";
    break;
  case OptionId::FolderDelete:
    done = folder_delete_index(index);
    error = "row_gone";
    break;
  case OptionId::FolderMoveUp:
    done = folder_move(index, -1);
    error = "row_gone";
    break;
  case OptionId::FolderMoveDown:
    done = folder_move(index, 1);
    error = "row_gone";
    break;
  case OptionId::FolderAddTitle:
    done = folder_add_title(index, option.external_key);
    error = "row_gone";
    break;
  case OptionId::FolderAddGames:
    done = true;
    break;
  case OptionId::FolderRemoveTitle:
    done = folder_remove_title_at(s_folder_detail_index, index);
    error = "row_gone";
    break;
  case OptionId::FolderGameMoveUp:
    done = folder_move_title(s_folder_detail_index, index, -1);
    error = "row_gone";
    break;
  case OptionId::FolderGameMoveDown:
    done = folder_move_title(s_folder_detail_index, index, 1);
    error = "row_gone";
    break;
  default:
    done = false;
    error = "not_actionable";
    break;
  }
  if (done)
    error.clear();
  return done;
}

bool remote_home_tab(const Option &option, const std::string &text,
                     std::string &error) {
  const int slot = static_cast<int>(option.payload);
  const HomeTabs::StockTab stock =
      option.id == OptionId::HomeTabRenameGames ||
              option.id == OptionId::HomeTabIconGames
          ? HomeTabs::StockTab::Games
          : HomeTabs::StockTab::Media;
  bool done = true;
  switch (option.id) {
  case OptionId::HomeTabCreate:
    done = HomeTabsStore::CreateNamed(slot, text);
    error = "row_gone";
    break;
  case OptionId::HomeTabRename:
    done = HomeTabsStore::RenameSlot(slot, text);
    error = "row_gone";
    break;
  case OptionId::HomeTabDelete:
    done = HomeTabsStore::DeleteSlot(slot);
    error = "row_gone";
    break;
  case OptionId::HomeTabDeleteGames:
    done = HomeTabsStore::DeleteStock(HomeTabsStore::StockRow::Games);
    error = "last_tab";
    break;
  case OptionId::HomeTabDeleteMedia:
    done = HomeTabsStore::DeleteStock(HomeTabsStore::StockRow::Media);
    error = "last_tab";
    break;
  case OptionId::HomeTabIcon:
    done = HomeTabsStore::SetSlotIcon(slot, text);
    error = HomeTabsStore::SlotUsed(slot) ? "invalid_icon" : "row_gone";
    break;
  case OptionId::HomeTabRenameGames:
  case OptionId::HomeTabRenameMedia:
    HomeTabs::RenameStock(stock, text);
    break;
  case OptionId::HomeTabIconGames:
  case OptionId::HomeTabIconMedia:
    done = HomeTabs::SetStockIcon(stock, text);
    error = "invalid_icon";
    break;
  default:
    done = false;
    error = "not_actionable";
    break;
  }
  if (done)
    error.clear();
  return done;
}

std::string remote_hex(const AniketosTheme::RGB &rgb) {
  char text[8];
  std::snprintf(text, sizeof(text), "#%02x%02x%02x", theme_channel(rgb.r),
                theme_channel(rgb.g), theme_channel(rgb.b));
  return text;
}

int remote_hex_digit(char character) {
  if (character >= '0' && character <= '9')
    return character - '0';
  if (character >= 'a' && character <= 'f')
    return character - 'a' + 10;
  if (character >= 'A' && character <= 'F')
    return character - 'A' + 10;
  return -1;
}

bool parse_remote_hex(const std::string &text, AniketosTheme::RGB &out) {
  if (text.size() != 7 || text[0] != '#')
    return false;
  int channels[3];
  for (int i = 0; i < 3; ++i) {
    const int high = remote_hex_digit(text[1 + i * 2]);
    const int low = remote_hex_digit(text[2 + i * 2]);
    if (high < 0 || low < 0)
      return false;
    channels[i] = high * 16 + low;
  }
  out = rgb_of(channels[0], channels[1], channels[2]);
  return true;
}

bool remote_choice_names(Page page, size_t row, const Option &option,
                         std::vector<std::string> &names) {
  names.clear();
  if (option.type != OptionType::Strings || option.string_count < 2 ||
      option.string_count > 40)
    return false;
  int &number = int_target(option.id);
  const int original = number;
  bool plain = true;
  for (int probe = 0; probe < 2 && plain; ++probe) {
    number = probe;
    plain = selector_index_for(option.id) == probe;
  }
  if (plain) {
    for (int index = 0; index < option.string_count && plain; ++index) {
      number = index;
      const std::vector<Option> probed = build_page(page);
      plain = row < probed.size() && probed[row].id == option.id;
      if (plain)
        names.push_back(probed[row].value);
    }
  }
  number = original;
  if (!plain)
    names.clear();
  return plain;
}

std::vector<std::string> remote_choice_labels(Page page, size_t row,
                                              const Option &option) {
  std::vector<std::string> names;
  const auto files = [&names](const std::vector<std::string> &list) {
    for (const std::string &file : list)
      names.push_back(AniketosUI::FileName(file));
  };
  switch (option.id) {
  case OptionId::MenuAppearanceSelector:
    names = {tr("vsh.appearance.dark"), tr("vsh.appearance.light")};
    break;
  case OptionId::PerformanceOverlayPosition:
    names = {tr("vsh.pos.top"), tr("vsh.pos.bottom")};
    break;
  case OptionId::MenuPosition:
    names = {tr("vsh.pos.left"), tr("vsh.pos.center"), tr("vsh.pos.right")};
    break;
  case OptionId::MenuRailPosition:
    names = {tr("vsh.pos.right"), tr("vsh.pos.left"), tr("vsh.pos.bottom"),
             tr("vsh.pos.top")};
    break;
  case OptionId::ControllerAnimationMode:
    names = {tr("vsh.common.off"),
             tr("controller.animation.breathe"),
             tr("controller.animation.pulse"),
             tr("controller.animation.rainbow"),
             tr("controller.animation.spectrum"),
             tr("controller.animation.neon")};
    break;
  case OptionId::ControllerLedAnimationMode:
    names = {tr("vsh.common.off"), tr("controller.leds.chase"),
             tr("controller.leds.countdown"), tr("controller.leds.blink")};
    break;
  case OptionId::VibrationTest:
    names = {tr("controller.vibration.short"), tr("controller.vibration.long"),
             tr("controller.vibration.heartbeat"),
             tr("controller.vibration.light"), tr("controller.vibration.heavy"),
             tr("controller.vibration.wave")};
    break;
  case OptionId::HomeVideoFile:
    files(HomeVideo::Videos());
    break;
  case OptionId::HomeImageFile:
    files(HomeVideo::Images());
    break;
  case OptionId::AccountAvatarFile:
    files(AccountAvatar::Files());
    break;
  case OptionId::CustomFontFile:
    files(AniketosTheme::CustomFont::Files());
    break;
  case OptionId::HomeBackgroundScope:
    names = {tr("vsh.home_bg.home_only"), tr("vsh.home_bg.system_screens")};
    break;
  case OptionId::ShellTilesShape:
    names = {tr("vsh.tiles.shape_standard"), tr("vsh.tiles.shape_rounded"),
             tr("vsh.tiles.shape_circle")};
    break;
  case OptionId::GameIconGame:
    for (const GameIcons::GameEntry &game : GameIcons::Games(false))
      names.push_back(game.name);
    break;
  case OptionId::GameIconFile:
    for (const GameIcons::IconFile &file : GameIcons::IconFiles(false))
      names.push_back(file.name);
    break;
  default:
    (void)remote_choice_names(page, row, option, names);
    break;
  }
  if (static_cast<int>(names.size()) != option.string_count)
    names.clear();
  return names;
}

uint64_t s_remote_rev = 0;

std::string remote_page_json(const std::string &requested,
                             const RemotePageRequest &request) {
  const std::vector<Option> options = build_page(request.page);
  cJSON *out = cJSON_CreateObject();
  cJSON_AddStringToObject(out, "page", requested.c_str());
  cJSON_AddStringToObject(out, "title", page_title(request.page).c_str());
  cJSON_AddNumberToObject(out, "rev", static_cast<double>(s_remote_rev));
  cJSON *rows = cJSON_AddArrayToObject(out, "rows");
  for (size_t index = 0; index < options.size(); ++index) {
    const Option &option = options[index];
    if (option.type == OptionType::Separator ||
        option.id == OptionId::ImportFiles || option.id == OptionId::Faq)
      continue;
    cJSON *row = cJSON_CreateObject();
    cJSON_AddStringToObject(row, "title", option.title.c_str());
    if (option.type != OptionType::Submenu && option.type != OptionType::Value)
      cJSON_AddStringToObject(row, "id", remote_row_key(option).c_str());
    switch (option.type) {
    case OptionType::Submenu:
      cJSON_AddStringToObject(row, "type", "submenu");
      cJSON_AddStringToObject(row, "target", remote_target(option).c_str());
      break;
    case OptionType::Toggle:
      if (option.id == OptionId::MenuMove ||
          option.id == OptionId::MenuRailMove) {
        const bool rail = option.id == OptionId::MenuRailMove;
        cJSON_AddStringToObject(row, "type", "position");
        cJSON_AddNumberToObject(row, "x", rail ? g_settings.vsh_rail_x
                                               : g_settings.vsh_menu_x);
        cJSON_AddNumberToObject(row, "y", rail ? g_settings.vsh_rail_y
                                               : g_settings.vsh_menu_y);
        cJSON_AddNumberToObject(row, "width", s_viewport_width);
        cJSON_AddNumberToObject(row, "height", s_viewport_height);
        cJSON_AddNumberToObject(
            row, "menu",
            g_settings.vsh_menu_width * g_settings.vsh_menu_scale);
        break;
      }
      cJSON_AddStringToObject(row, "type", "toggle");
      cJSON_AddBoolToObject(row, "value", option.value == "1");
      break;
    case OptionType::SliderInt:
    case OptionType::SliderFloat: {
      const bool is_float = option.type == OptionType::SliderFloat;
      cJSON_AddStringToObject(row, "type", "slider");
      cJSON_AddNumberToObject(row, "value", option_slider_number(option));
      cJSON_AddNumberToObject(row, "min", is_float ? option.minimum_f
                                                   : option.minimum_i);
      cJSON_AddNumberToObject(row, "max", is_float ? option.maximum_f
                                                   : option.maximum_i);
      cJSON_AddNumberToObject(row, "step", option_slider_step(option));
      cJSON_AddBoolToObject(row, "float", is_float);
      cJSON_AddStringToObject(row, "text", option.value.c_str());
      break;
    }
    case OptionType::Strings: {
      cJSON_AddStringToObject(row, "type", "choice");
      cJSON_AddNumberToObject(row, "value", option.string_index);
      cJSON_AddNumberToObject(row, "count", option.string_count);
      cJSON_AddStringToObject(row, "text", option.value.c_str());
      cJSON *labels = cJSON_AddArrayToObject(row, "labels");
      for (const std::string &label :
           remote_choice_labels(request.page, index, option))
        cJSON_AddItemToArray(labels, cJSON_CreateString(label.c_str()));
      if (option.id == OptionId::CustomFontFile)
        cJSON_AddStringToObject(row, "preview", "font");
      if (option.id == OptionId::ShellToggleStyle) {
        cJSON_AddStringToObject(row, "preview", "switch");
        cJSON_AddItemToObject(row, "styles",
                              AniketosTheme::ToggleStyles::PreviewJson());
      }
      break;
    }
    case OptionType::ColorSlider: {
      const std::string hex = remote_hex(color_of(option.id));
      cJSON_AddStringToObject(row, "type", "colour");
      cJSON_AddStringToObject(row, "value", hex.c_str());
      cJSON_AddStringToObject(row, "rgb", hex.c_str());
      break;
    }
    case OptionType::Action:
      if (option.id == OptionId::FolderAddGames) {
        cJSON_AddStringToObject(row, "type", "submenu");
        const std::string target =
            "folder_add_game." + std::to_string(option.payload);
        cJSON_AddStringToObject(row, "target", target.c_str());
        break;
      }
      cJSON_AddStringToObject(row, "type", "action");
      if (!option.value.empty())
        cJSON_AddStringToObject(row, "text", option.value.c_str());
      if (const char *input = remote_input(option.id)) {
        cJSON_AddStringToObject(row, "input", input);
        cJSON_AddStringToObject(row, "current",
                                remote_input_text(option).c_str());
      }
      break;
    case OptionType::Separator:
      break;
    case OptionType::Value:
      cJSON_AddStringToObject(row, "type", "value");
      cJSON_AddStringToObject(row, "value", option.value.c_str());
      cJSON_AddBoolToObject(row, "wide", option.wide_value);
      break;
    }
    switch (remote_flag(option)) {
    case RemoteRowFlag::Danger:
      cJSON_AddStringToObject(row, "danger", "confirm");
      break;
    case RemoteRowFlag::Disconnects:
      cJSON_AddStringToObject(row, "danger", "confirm");
      cJSON_AddBoolToObject(row, "disconnects", true);
      break;
    case RemoteRowFlag::Reveal:
      cJSON_AddStringToObject(row, "danger", "reveal");
      break;
    case RemoteRowFlag::Identity:
      cJSON_AddBoolToObject(row, "identity", true);
      break;
    case RemoteRowFlag::Trusted:
      cJSON_AddBoolToObject(row, "trusted", true);
      break;
    case RemoteRowFlag::None:
      break;
    }
    cJSON_AddItemToArray(rows, row);
  }
  return onion_cjson::print_owned(out);
}

void *remote_power_later(void *arg) {
  usleep(500 * 1000);
  bool failed = false;
  switch (static_cast<RemotePowerAction>(reinterpret_cast<intptr_t>(arg))) {
  case RemotePowerAction::Rest:
    failed = sceApplicationSystemSuspend() != 0;
    break;
  case RemotePowerAction::Reboot:
    failed = sceSystemServiceRequestReboot() != 0;
    break;
  case RemotePowerAction::PowerOff:
    failed = sceSystemStateMgrTurnOff() != 0;
    break;
  case RemotePowerAction::RestartUi:
    failed = !IPC_Client::getInstance(false).RestartShellUI();
    break;
  case RemotePowerAction::Unload:
    IPC_Client::getInstance(false).ShutdownStack();
    break;
  }
  if (failed)
    notify("notify.vsh.power.failed");
  return nullptr;
}

bool remote_power_action(OptionId id, RemotePowerAction &out) {
  switch (id) {
  case OptionId::RestMode:
    out = RemotePowerAction::Rest;
    return true;
  case OptionId::RebootConsole:
    out = RemotePowerAction::Reboot;
    return true;
  case OptionId::PowerOff:
    out = RemotePowerAction::PowerOff;
    return true;
  case OptionId::RestartShell:
    out = RemotePowerAction::RestartUi;
    return true;
  case OptionId::UnloadStack:
    out = RemotePowerAction::Unload;
    return true;
  default:
    return false;
  }
}

bool remote_move_position(OptionId id, const std::string &value,
                          std::string &error) {
  float x = 0.0f;
  float y = 0.0f;
  char tail = 0;
  if (std::sscanf(value.c_str(), "%f,%f%c", &x, &y, &tail) != 2 ||
      !std::isfinite(x) || !std::isfinite(y)) {
    error = "bad_request";
    return false;
  }
  if (id == OptionId::MenuRailMove) {
    g_settings.vsh_rail_x = x;
    g_settings.vsh_rail_y = y;
    enter_free_rail();
    clamp_rail_position();
  } else {
    g_settings.vsh_menu_x = x;
    g_settings.vsh_menu_y = y;
    clamp_menu_position();
  }
  request_save();
  return true;
}

bool remote_change(const Option &option, const RemoteChange &change,
                   std::string &error) {
  if (option.id == OptionId::MenuMove || option.id == OptionId::MenuRailMove)
    return remote_move_position(option.id, change.value, error);
  switch (option.type) {
  case OptionType::Toggle: {
    const bool wanted = change.value == "1" || change.value == "true";
    if (!wanted && change.value != "0" && change.value != "false") {
      error = "bad_request";
      return false;
    }
    if ((option.value == "1") == wanted)
      return true;
    if (option.id == OptionId::DevkitOverlayInfo && wanted) {
      flip_toggle(option.id);
      request_save();
      return true;
    }
    activate(option);
    return true;
  }
  case OptionType::SliderInt:
  case OptionType::SliderFloat: {
    char *end = nullptr;
    const float wanted = std::strtof(change.value.c_str(), &end);
    if (change.value.empty() || *end || !std::isfinite(wanted)) {
      error = "bad_request";
      return false;
    }
    const float step = option_slider_step(option);
    const float delta = (wanted - option_slider_number(option)) / step;
    const int steps = static_cast<int>(
        std::lround(std::clamp(delta, -400.0f, 400.0f)));
    if (steps != 0)
      change_option(option, steps);
    return true;
  }
  case OptionType::Strings: {
    char *end = nullptr;
    const long wanted = std::strtol(change.value.c_str(), &end, 10);
    if (change.value.empty() || *end || wanted < 0 ||
        wanted >= option.string_count) {
      error = "bad_request";
      return false;
    }
    const int steps =
        static_cast<int>(wanted) - selector_index_for(option.id);
    if (steps != 0)
      change_option(option, steps);
    return true;
  }
  case OptionType::ColorSlider: {
    AniketosTheme::RGB rgb{};
    if (!parse_remote_hex(change.value, rgb)) {
      error = "bad_request";
      return false;
    }
    write_color(option.id, rgb);
    finish_change(option.id);
    return true;
  }
  case OptionType::Action: {
    if (option.id == OptionId::FolderNew ||
        option.id == OptionId::FolderRename ||
        option.id == OptionId::FolderDelete ||
        option.id == OptionId::FolderMoveUp ||
        option.id == OptionId::FolderMoveDown ||
        option.id == OptionId::FolderAddGames ||
        option.id == OptionId::FolderAddTitle ||
        option.id == OptionId::FolderRemoveTitle ||
        option.id == OptionId::FolderGameMoveUp ||
        option.id == OptionId::FolderGameMoveDown)
      return remote_folder(option, change.value, error);
    if (remote_input(option.id) || option.id == OptionId::HomeTabDelete ||
        option.id == OptionId::HomeTabDeleteGames ||
        option.id == OptionId::HomeTabDeleteMedia)
      return remote_home_tab(option, change.value, error);
    if (!change.action) {
      error = "bad_request";
      return false;
    }
    RemotePowerAction power{};
    if (remote_power_action(option.id, power))
      return RemotePower(power, error);
    activate(option);
    return true;
  }
  case OptionType::Submenu:
  case OptionType::Value:
  case OptionType::Separator:
    break;
  }
  error = "not_actionable";
  return false;
}

}

bool RemotePage(const std::string &page, std::string &json,
                std::string &error) {
  RemotePageRequest request;
  if (!parse_remote_page(page, request)) {
    error = "not_found";
    return false;
  }
  RemoteView view(request);
  json = remote_page_json(page.empty() ? "root" : page, request);
  return true;
}

bool RemoteApply(const RemoteChange &change, std::string &json,
                 std::string &error) {
  RemotePageRequest request;
  if (!parse_remote_page(change.page, request)) {
    error = "not_found";
    return false;
  }
  if (s_moving || s_confirming != OptionId::None) {
    error = "retry";
    return false;
  }
  if (s_game_session) {
    error = "in_game";
    return false;
  }
  {
    RemoteView view(request);
    const std::vector<Option> options = build_page(request.page);
    const Option *option = nullptr;
    for (const Option &candidate : options) {
      if (candidate.type == OptionType::Submenu ||
          candidate.type == OptionType::Value ||
          candidate.type == OptionType::Separator)
        continue;
      if (remote_row_key(candidate) == change.row) {
        option = &candidate;
        break;
      }
    }
    if (!option) {
      error = "row_gone";
      return false;
    }
    const RemoteRowFlag flag = remote_flag(*option);
    if (flag == RemoteRowFlag::Identity) {
      error = "console_only";
      return false;
    }
    if (flag != RemoteRowFlag::None && !change.trusted) {
      error = "approval_required";
      return false;
    }
    const Page applied_page = request.page;
    const OptionId applied_id = option->id;
    if (!remote_change(*option, change, error))
      return false;
    ++s_remote_rev;
    SweetyPanel::Refresh();
    if (applied_page == Page::FolderDetail &&
        applied_id == OptionId::FolderDelete)
      return RemotePage("folders", json, error);
    return RemotePage(change.page, json, error);
  }
}

bool RemoteAccountAvatar(const std::string &file, bool trusted,
                         std::string &error) {
  const auto row = [](OptionId id) {
    return std::to_string(static_cast<int>(id));
  };
  std::string json;
  if (!file.empty()) {
    const int index = index_of(AccountAvatar::Files(), file);
    if (index < 0) {
      error = "not_found";
      return false;
    }
    if (!RemoteApply({"home_avatar", row(OptionId::AccountAvatarFile),
                      std::to_string(index), false, trusted},
                     json, error))
      return false;
  }
  return RemoteApply({"home_avatar", row(OptionId::AccountAvatarEnabled),
                      file.empty() ? "0" : "1", false, trusted},
                     json, error);
}

bool RemoteRescan(const std::string &kind) {
  if (kind == "video")
    HomeVideo::Videos(true);
  else if (kind == "picture")
    HomeVideo::Images(true);
  else if (kind == "avatar")
    AccountAvatar::Files(true);
  else if (kind == "font")
    AniketosTheme::CustomFont::Files(true);
  else if (kind != "icon" && kind != "particle")
    return false;
  ++s_remote_rev;
  return true;
}

bool RemotePower(RemotePowerAction action, std::string &error) {
  if ((action == RemotePowerAction::RestartUi &&
       !AniketosRuntime::service_available(false, "shell-restart")) ||
      (action == RemotePowerAction::Unload &&
       !AniketosRuntime::service_available(false, "stack-shutdown"))) {
    error = "unavailable";
    return false;
  }
  (void)flush_save();
  pthread_t thread;
  if (pthread_create(&thread, nullptr, remote_power_later,
                     reinterpret_cast<void *>(static_cast<intptr_t>(action))) !=
      0) {
    error = "unavailable";
    return false;
  }
  pthread_detach(thread);
  Hide();
  return true;
}
