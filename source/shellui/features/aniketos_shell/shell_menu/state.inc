constexpr const char *kMenuBrandName = "Aniketos";
constexpr const char *kOverlayName = "id_anivsh_shell_overlay";
constexpr const char *kControlsName = "id_anivsh_shell_controls";
constexpr const char *kClockDateName = "id_anivsh_shell_clock_date";
constexpr const char *kBackgroundDirectory = ANIKETOS_DIST_USER_DATA_ROOT "/ShellUI/background";
constexpr size_t kMaxVisibleOptions = 10;

constexpr int kColorLevels = 20;
constexpr int kColorWhite = 72;
constexpr int kControlLabelCount = 2;
enum class ColorMode { Hue, Brightness, Saturation, Count };
constexpr float kReferenceWidth = 1920.0f;
constexpr float kReferenceHeight = 1080.0f;
constexpr char kCelsiusSuffix[] = "\xC2\xB0" "C";

constexpr const char *kTouchPadIcon = "cxml://ui3/iconid_controller_key_touchpad";

enum class Page {
  Main,
  ConsoleManagement,
  DateTime,
  DiscPlayer,
  Information,
  HiddenApps,
  SystemTiles,
  Power,
  Fan,
  PowerIndicator,
  Buzzer,
  Controller,
  ControllerLightBar,
  ControllerLeds,
  ControllerVibration,
  ControllerSpeaker,
  ControllerDs4,
  HomeScreen,
  Folders,
  FolderDetail,
  FolderGame,
  FolderAddGame,
  HomeBackground,
  HomeBgVideo,
  HomeBgImage,
  HomeBgEffects,
  HomeParticles,
  ShellClock,
  ShellClockTime,
  ShellClockDate,
  HomeTabs,
  HomeTabDetail,
  HomeTabIcon,
  ShellTiles,
  HomeTileShape,
  HomeGameIcons,
  HomeGameIconChange,
  HomeProfile,
  HomeAvatar,
  SystemCustomize,
  GlobalCustomization,
  ShellBackground,
  ShellOutline,
  ShellUIPanels,
  IconColor,
  SystemBranding,
  SystemFont,
  OSD,
  HomeScreenOSD,
  HomeScreenOSDSettings,
  PerformanceOSD,
  Customize,
  MenuAppearance,
  MenuText,
  ScalePosition,
  Keyboard,
  Debug,
  Settings,
  Services,
};
enum class HomeTabDetailKind { Games, Media, Custom };
struct HomeTabDetailState {
  HomeTabDetailKind kind = HomeTabDetailKind::Games;
  int slot = 0;
};
enum class OptionType {
  Submenu,
  Toggle,
  SliderInt,
  SliderFloat,
  Strings,
  Action,
  Value,
  ColorSlider,
  Separator,
};
enum class OptionId {
  None,
  GlobalThemeEnabled,
  GlobalThemeAnimation,
  GlobalThemeAnimationSpeed,
  MenuAppearanceSelector,
  OverlayEnabled,
  OverlayFps,
  OverlayResolution,
  OverlayCpu,
  OverlaySoc,
  OverlayFan,
  OverlayRam,
  OverlayFreeRam,
  OverlayStorage,
  OverlayFirmware,
  OverlayUptime,
  OverlayIp,
  OverlayRefresh,
  OverlayFpsPrecision,
  OverlayTempUnit,
  OverlayMemoryUnit,
  OverlayTextSize,
  OverlayHorizontal,
  OverlayVertical,
  PerformanceOverlayEnabled,
  PerformanceOverlayBackground,
  PerformanceOverlayAllCpuUsage,
  PerformanceOverlayPosition,
  PerformanceOverlayCpu,
  PerformanceOverlayGpu,
  PerformanceOverlayRam,
  PerformanceOverlayIp,
  PerformanceOverlayFps,
  PerformanceOverlayFan,
  RevealSerialNumber,
  BuzzerVolume,
  BuzzerShort,
  BuzzerError,
  BuzzerLong,
  PowerIndicatorColor,
  FanDynamic,
  FanThreshold,
  ControllerRestore,
  ControllerAnimationMode,
  ControllerAnimationStop,
  ControllerLedAnimationMode,
  VibrationStrength,
  VibrationTest,
  VibrationStop,
  PlayerLeds,
  LightBrightness,
  LedRestore,
  ShellBackgroundEnabled,
  ShellBackgroundForceHome,
  ShellBackgroundAnimation,
  ShellBackgroundAnimationSpeed,
  ShellBackgroundPs3Waves,
  HomeVideoEnabled,
  HomeBackgroundScope,
  ImportFiles,
  Faq,
  HomeVideoRandom,
  HomeVideoInterval,
  HomeVideoFile,
  HomeVideoSound,
  HomeVideoVolume,
  HomeVideoRefresh,
  AccountAvatarEnabled,
  AccountAvatarFile,
  AccountAvatarRefresh,
  CustomFontEnabled,
  PadSpeakerMirror,
  PadSpeakerVolume,
  CustomFontFile,
  DevkitOverlayInfo,
  DevkitOverlayExpired,
  HomeImageEnabled,
  HomeImageRandom,
  HomeImageInterval,
  HomeImageFile,
  HomeImageRefresh,
  HomeBackgroundFade,
  HomeBackgroundDim,
  HomeBackgroundHaze,
  HomeBackgroundVignette,
  HomeBackgroundEdges,
  HomeParticlesEnabled,
  HomeParticlesCount,
  HomeParticlesStyle,
  HomeParticlesHue,
  HomeParticlesSpeed,
  HomePresenceDot,
  HomeTabRenameGames,
  HomeTabRenameMedia,
  HomeTabRestoreDefaults,
  HomeTabIconGames,
  HomeTabIconMedia,
  HomeTabIconNone,
  HomeTabReset,
  HomeTabCreate,
  HomeTabRename,
  HomeTabIcon,
  HomeTabToggle,
  HomeTabDelete,
  HomeTabMoveLeft,
  HomeTabMoveRight,
  HomeTabOpenGames,
  HomeTabOpenMedia,
  HomeTabOpenCustom,
  HomeHideApps,
  HiddenAppShow,
  HiddenAppsShowAll,
  HomeTilePsPlus,
  HomeTilePsStore,
  HomeTileDiscover,
  HomeTileAllApps,
  HomeTileWelcome,
  HomeTileLiveTv,
  OskGlyphKey,
  OskEmoji,
  MouseControl,
  ShellToggleStyle,
  HenButtonIcon,
  ShellBackgroundParticles,
  ShellTilesCircular,
  ShellTilesShape,
  GameIconsEnabled,
  GameIconGame,
  GameIconFile,
  GameIconRemove,
  ShellTilesCornerRadius,
  ShellTilesOutlineEnabled,
  ShellTilesOutlineSyncBackground,
  ShellTilesOutlineAnimation,
  ShellTilesOutlineAnimationSpeed,
  ShellClockEnabled,
  ShellClockSeconds,
  ShellClockDate,
  ShellClockYear,
  ShellClockHourFormat,
  ShellClockDateOrder,
  ShellClockMonthStyle,
  ShellClockWeekdayStyle,
  ShellClockDateSeparator,
  ShellClockTimeFontSize,
  ShellClockDateFontSize,
  ShellClockDateSpacing,
  ShellClockReset,
  ShellUIPanelsEnabled,
  ShellUIPanelsAnimation,
  ShellUIPanelsAnimationSpeed,
  ShellUIPanelsStrength,
  ShellUIPanelsOpacity,
  IconColorEnabled,
  IconColorAnimation,
  IconColorAnimationSpeed,
  ShellGlowIntensity,
  ShellRestoreOriginal,
  MenuControls,
  CustomizationEnabled,
  LogoColorEnabled,
  ColorGlobal,
  ColorController,
  ColorController2,
  ColorBackground,
  ColorGlow,
  ColorOutline,
  ColorPanels,
  ColorIcon,
  ColorClockTime,
  ColorClockDate,
  ColorLogo,
  ColorMenuRight,
  MenuMove,
  MenuPosition,
  MenuRailMove,
  MenuRailPosition,
  MenuResetPosition,
  MenuScale,
  MenuTextSize,
  MenuFontWeight,
  MenuWidth,
  MenuColorAnimation,
  MenuColorAnimationSpeed,
  ResetConfig,
  RefreshHome,
  RestartShell,
  RestMode,
  RebootConsole,
  PowerOff,
  UnloadStack,
  Ds4InPs5Games,
  GlobalThemeReset,
  ShellOutlineReset,
  ShellUIPanelsReset,
  IconColorReset,
  SystemBrandingReset,
  CustomFontRefresh,
  MenuResetLook,
  DateTimeUpdate,
  DateTimeSource,
  DateTimeAuto,
  DiscClosePlayer,
  DiscEject,
  ServiceWeb,
  ServiceSh,
  ServiceGdb,
  ServiceRpc,
  ServiceFtp,
  ServiceKlog,
  MountExternalDrives,
  MenuOpacity,
  MenuRailCurve,
  MenuRailSize,
  MenuParticles,
  MenuParticlesCount,
  MenuParticlesSpeed,
  MenuParticlesStyle,
  FolderOpen,
  FolderNew,
  FolderRename,
  FolderDelete,
  FolderMoveUp,
  FolderMoveDown,
  FolderGameOpen,
  FolderAddGames,
  FolderAddTitle,
  FolderRemoveTitle,
  FolderGameMoveUp,
  FolderGameMoveDown,
  HomeTabStockMoveLeft,
  HomeTabStockMoveRight,
  HomeTabDeleteGames,
  HomeTabDeleteMedia,
};

extern "C" int sceSystemStateMgrTurnOff(void);
extern "C" int sceSystemServiceRequestReboot(void);
extern "C" int sceApplicationSystemSuspend(void);

using AniketosUI::MonotonicMs;
using Color = AniketosUI::Color;

struct Option {
  std::string title;
  OptionType type = OptionType::Value;

  bool wide_value = false;
  OptionId id = OptionId::None;
  Page target = Page::Main;
  std::string value;
  int minimum_i = 0;
  int maximum_i = 0;
  int step_i = 1;
  float minimum_f = 0.0f;
  float maximum_f = 0.0f;
  float step_f = 0.0f;
  int string_count = 0;
  int string_index = 0;
  uint64_t payload = 0;
  std::string external_key;
};

int selector_index_for(OptionId id);

struct PageState {
  Page page = Page::Main;
  size_t selected = 0;
  size_t scroll = 0;
  OptionId selected_id = OptionId::None;

  uint32_t selected_key = 0;
  bool selection_initialized = false;
};

void reset_page_selection(PageState &state) {
  state.selected = 0;
  state.scroll = 0;
  state.selected_id = OptionId::None;
  state.selected_key = 0;
  state.selection_initialized = false;
}

struct Widgets {
  MonoObject *controls = nullptr;
  MonoObject *control_icon_touchpad = nullptr;
  MonoObject *control_labels[kControlLabelCount]{};
  MonoObject *overlay = nullptr;
  MonoObject *clock_date = nullptr;
};

MonoObject *s_host = nullptr;
uint32_t s_host_handle = 0;
MonoClass *s_widget_class = nullptr;
AniketosUI::Pui::Runtime s_pui{};

AniketosUI::Pui::Runtime s_pui_home{};
MonoObject *s_control_font = nullptr;
MonoObject *s_clock_date_font = nullptr;
MonoObject *s_overlay_font = nullptr;

MonoObject *s_clock_layer = nullptr;
uint32_t s_control_font_handle = 0;
uint32_t s_clock_date_font_handle = 0;
int s_clock_date_font_size = 0;
uint32_t s_overlay_font_handle = 0;
int s_overlay_font_size = 0;
Widgets s_widgets{};
std::vector<PageState> s_stack{PageState{}};

std::vector<PageState> s_shell_stack{PageState{}};
HomeTabDetailState s_home_tab_detail{};
bool s_game_session = false;
float s_viewport_width = kReferenceWidth;
float s_viewport_height = kReferenceHeight;

float home_layout_width() { return s_viewport_width; }
bool s_viewport_valid = false;
bool s_attached = false;

bool s_overlay_dirty = true;
bool s_moving = false;
bool s_rail_moving = false;
float s_last_rail_move_tick_ms = 0;
int s_folder_detail_index = -1;
int s_folder_game_index = -1;

void set_rail_position(int position) {
  g_settings.vsh_rail_position = position;
  if (position >= 0 && position < 4)
    g_settings.vsh_rail_horizontal = position >= 2;
}

void enter_free_rail() {
  const int current = g_settings.vsh_rail_position;
  if (current >= 0 && current < 4)
    g_settings.vsh_rail_horizontal = current >= 2;
  g_settings.vsh_rail_position = 4;
}

Option s_confirm_option{};
bool s_show_serial = false;

bool s_remote_view = false;

int s_player_leds = 0;
int s_light_brightness = 0;
int s_vibration_test = 0;
size_t s_game_icon_game = 0;
size_t s_game_icon_file = 0;
bool s_home_tab_visible = true;
bool s_big_qr = false;
bool s_big_help = false;
int s_pending_tab_open = -1;

OptionId s_confirming = OptionId::None;
int s_confirming_folder = -1;
std::vector<uint32_t> s_widget_handles;
uint64_t s_host_generation = 0;
uint64_t s_last_overlay_sample = 0;
uint64_t s_last_move_tick_ms = 0;
uint64_t s_menu_color_frame_ms = 0;
bool s_menu_color_frame_valid = false;

uint64_t s_global_color_sample_ms = 0;

AniketosUI::MenuStyle s_menu_visual_style{};
bool s_menu_visual_style_initialized = false;
uint64_t s_menu_visual_phase_origin_ms = 0;

bool s_save_pending = false;
uint64_t s_save_due_ms = 0;
bool s_deferred_avatar_refresh = false;

void request_save() {
  s_save_pending = true;
  s_save_due_ms = MonotonicMs() + 400;
}

bool flush_save() {
  s_save_pending = false;
  return SaveSettings();
}
