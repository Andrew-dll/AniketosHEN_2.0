#include "aniketos_shell/rn_scripts/script_injector.hpp"

#include "aniketos_shell/core/embedded_assets.hpp"
#include "aniketos_shell/games/content_info.hpp"
#include "aniketos_shell/games/trophy_tools.hpp"
#include "aniketos_shell/folders/folders.hpp"
#include "aniketos_shell/home/hen_menu.hpp"
#include "aniketos_shell/home/home_tabs_store.hpp"
#include "aniketos_shell/home/home_rows.hpp"
#include "aniketos_shell/home/home_tabs.hpp"
#include "aniketos_shell/home/web_tiles.hpp"
#include "aniketos_shell/system_ui/game_icons.hpp"
#include "aniketos_shell/rn_scripts/js_string.hpp"
#include "aniketos_shell/rn_scripts/rn_reload.hpp"
#include "aniketos_theme/clock/shell_clock.hpp"
#include "aniketos_theme/customization.hpp"
#include "aniketos_ui/mono_reflect.hpp"
#include "hooked_funcs.hpp"
#include "homeui_top_nav_patch.hpp"
#include "x5guard/diag.hpp"
#include "x5guard/dumper.hpp"
#include "x5guard/guard.hpp"
#include "x5guard/psn_shield.hpp"

#include <aniketos/detour.h>
#include <aniketos/distribution.h>
#include <aniketos/fs.h>
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <iterator>
#include <mutex>
#include <optional>
#include <string>
#include <unistd.h>

namespace ScriptInjector {
namespace {

namespace Diag = X5Guard::Diag;

constexpr const char *kPending = ANIKETOS_DIST_JS_PENDING_PATH;
constexpr const char *kHomeScriptUrl = "aniketos-home.js";
constexpr const char *kUnconfirmed = ANIKETOS_DIST_JS_UNCONFIRMED_PATH;
constexpr int kUnconfirmedStartsAllowed = 2;
constexpr int kPauseMax = 32;
constexpr const char *kOff = ANIKETOS_DIST_USER_DATA_ROOT "/no_home_js";
constexpr const char *kExecutorNamespace =
    "ReactNative.JavaScriptCore.Executor";
constexpr const char *const kExecutorNames[] = {"JSJavaScriptExecutor",
                                                "JSCJavaScriptExecutor"};
constexpr int kRestartsAllowed = 2;

constexpr const char kMessagePrefix[] = "ANIKETOS";
constexpr size_t kMessagePrefixLength = sizeof(kMessagePrefix) - 1;
constexpr const char kDiagPrefix[] = "ANIKETOS:diag|";
constexpr size_t kDiagPrefixLength = sizeof(kDiagPrefix) - 1;
constexpr const char kWebPrefix[] = "ANIKETOS:web|";
constexpr size_t kWebPrefixLength = sizeof(kWebPrefix) - 1;
constexpr const char kTrophyPrefix[] = "ANIKETOS:trophy|";
constexpr size_t kTrophyPrefixLength = sizeof(kTrophyPrefix) - 1;
constexpr const char kTabsPrefix[] = "ANIKETOS:tabs|";
constexpr size_t kTabsPrefixLength = sizeof(kTabsPrefix) - 1;
constexpr const char kX5GuardPrefix[] = "ANIKETOS:x5guard|";
constexpr size_t kX5GuardPrefixLength = sizeof(kX5GuardPrefix) - 1;
constexpr const char kWebAlive[] = "ANIKETOS web alive";
constexpr const char kHomeAlive[] = "ANIKETOS alive";
constexpr const char kMenuPrefix[] = "ANIKETOS:menu";

struct Unconfirmed {
  int count = 0;
  int pause = 1;
  int left = 0;
};

struct AppStarts {
  bool unconfirmed = false;
  int restarts = 0;
};

using RunScript = void (*)(MonoObject *, MonoObject *);
using ConsoleLog = void (*)(MonoString *, int, void *, void *);

RunScript s_run_script_original = nullptr;
ConsoleLog s_console_log_original = nullptr;
MonoClass *s_executor_class = nullptr;
std::string s_executor_name = kExecutorNames[0];
MonoMethod *s_eval_method = nullptr;
std::atomic<bool> s_disabled{false};
std::atomic<bool> s_home_alive{false};
char s_left_out_script[64] = {};
std::mutex s_state_mutex;
Unconfirmed s_unconfirmed;
AppStarts s_home_starts;
AppStarts s_control_center_starts;
AppStarts s_browser_starts;
std::atomic<bool> s_browser_disabled{false};
std::string s_last_js;

void note_app_start(AppStarts &starts, const char *app,
                    std::atomic<bool> &disabled = s_disabled) {
  std::lock_guard<std::mutex> lock(s_state_mutex);
  if (!starts.unconfirmed)
    return;
  ++starts.restarts;
  if (starts.restarts < kRestartsAllowed || disabled)
    return;
  disabled = true;
  Diag::FeatureOff("ScriptInjector",
                   std::string(app) + " started " +
                       std::to_string(starts.restarts) +
                       " times before it ran with the script; scripts out "
                       "until ShellUI starts again; last: " +
                       s_last_js);
}

std::string describe(MonoObject *object) {
  if (!object || !mono_object_to_string)
    return {};
  MonoObject *exception = nullptr;
  MonoString *shown = mono_object_to_string(object, &exception);
  return exception || !shown ? std::string() : Mono_to_String(shown);
}

Unconfirmed read_unconfirmed() {
  Unconfirmed record;
  const int fd = open(kUnconfirmed, O_RDONLY);
  if (fd < 0)
    return record;
  char text[48] = {};
  const ssize_t length = read(fd, text, sizeof(text) - 1);
  close(fd);
  int count = 0;
  int pause = 1;
  int left = 0;
  const int fields =
      length > 0 ? std::sscanf(text, "%d %d %d", &count, &pause, &left) : 0;
  record.count = fields >= 1 && count > 0 ? count : 1;
  record.pause = fields >= 2 ? std::clamp(pause, 1, kPauseMax) : 1;
  record.left = fields >= 3 ? std::clamp(left, 0, kPauseMax) : 0;
  return record;
}

bool write_unconfirmed(const Unconfirmed &record) {
  const int fd = open(kUnconfirmed, O_WRONLY | O_CREAT | O_TRUNC, 0644);
  if (fd < 0)
    return false;
  char text[48];
  const int length = std::snprintf(text, sizeof(text), "%d %d %d\n",
                                   record.count, record.pause, record.left);
  const bool ok = write(fd, text, length) == length;
  close(fd);
  return ok;
}

const char *script_component(const std::string &name) {
  static const char *const kKnown[] = {"HomeScript",  "ControlCenterScript",
                                       "TrophyTools", "ContentInfo",
                                       "WebTiles",    "PsnShield"};
  for (const char *known : kKnown)
    if (name == known)
      return known;
  return "Script";
}

void note_script_shape(const std::string &line) {
  const size_t component_end = line.find('|', kDiagPrefixLength);
  const size_t what_end = component_end == std::string::npos
                              ? component_end
                              : line.find('|', component_end + 1);
  if (what_end == std::string::npos || what_end + 1 >= line.size() ||
      what_end == component_end + 1)
    return;
  const size_t detail_start = line.find('|', what_end + 1);
  Diag::Note(
      Diag::Kind::Script,
      line.substr(component_end + 1, what_end - component_end - 1).c_str(),
      line[what_end + 1] == '1',
      detail_start == std::string::npos
          ? std::string()
          : line.substr(detail_start + 1, 120),
      script_component(line.substr(kDiagPrefixLength,
                                   component_end - kDiagPrefixLength)));
}

void console_log_hook(MonoString *message, int level, void *a, void *b) {
  const std::string text = Mono_to_String(message);
  if (text.starts_with(kMessagePrefix)) {
    std::lock_guard<std::mutex> lock(s_state_mutex);
    s_last_js = text.substr(text.starts_with(kDiagPrefix) ? kDiagPrefixLength
                                                          : kMessagePrefixLength,
                            60);
  }
  const bool web_tile = text.starts_with(kWebPrefix);
  if (web_tile)
    WebTiles::HandleScriptMessage(text.substr(kWebPrefixLength));
  if (text.starts_with("[AFOLDERS]"))
    Folders::ConsoleMessage(text);
  if (text.starts_with(kTabsPrefix)) {
    const std::string rest = text.substr(kTabsPrefixLength);
    size_t at = 0;
    while (at < rest.size()) {
      const size_t bar = rest.find('|', at);
      if (bar == std::string::npos)
        break;
      const std::string kind = rest.substr(at, bar - at);
      const size_t next = rest.find('|', bar + 1);
      const std::string csv = rest.substr(
          bar + 1, next == std::string::npos ? std::string::npos
                                             : next - bar - 1);
      if (kind == "game")
        HomeTabsStore::NoteStockTitles(HomeTabsStore::StockRow::Games, csv);
      else if (kind == "media")
        HomeTabsStore::NoteStockTitles(HomeTabsStore::StockRow::Media, csv);
      if (next == std::string::npos)
        break;
      at = next + 1;
    }
  }
  const bool diag = text.starts_with(kDiagPrefix);
  if (diag)
    note_script_shape(text);
  if (text.starts_with(kMessagePrefix) && !web_tile && !diag) {
    if (text.starts_with(kWebAlive)) {
      std::lock_guard<std::mutex> lock(s_state_mutex);
      s_browser_starts = {};
    }
    if (text.starts_with(kHomeAlive)) {
      std::lock_guard<std::mutex> lock(s_state_mutex);
      unlink(kUnconfirmed);
      s_unconfirmed = {};
      const bool control_center =
          text.find("app=control-center") != std::string::npos;
      if (!control_center)
        s_home_alive.store(true, std::memory_order_release);
      AppStarts &starts =
          control_center ? s_control_center_starts : s_home_starts;
      starts = {};
    }
    if (text.starts_with(kMenuPrefix))
      HenMenu::Request();
    if (text.starts_with(kX5GuardPrefix)) {
      const std::string rest = text.substr(kX5GuardPrefixLength);
      const size_t bar = rest.find('|');
      if (bar != std::string::npos && bar > 0)
        X5Guard::Report(X5Guard::Shield::PsnBlocker,
                        rest.substr(0, bar).c_str(),
                        rest.substr(bar + 1, 120));
    }
    if (text.starts_with(kTrophyPrefix))
      TrophyTools::HandleScriptMessage(text.substr(kTrophyPrefixLength));
  }
  if (s_console_log_original)
    s_console_log_original(message, level, a, b);
}

bool eval(MonoObject *executor, const char *source, const char *url,
          std::string *error = nullptr) {
  if (!s_eval_method) {
    if (error)
      *error = s_executor_name + ".EvalScript not found";
    return false;
  }
  bool is_module = false;
  void *args[3] = {mono_string_new(mono_domain_get(), source),
                   mono_string_new(mono_domain_get(), url), &is_module};
  MonoObject *exception = nullptr;
  mono_runtime_invoke(s_eval_method, executor, args, &exception);
  if (exception) {
    std::string message = describe(exception).substr(0, 1500);
    for (char &c : message)
      if (c == '\n' || c == '\r')
        c = ' ';
    if (error)
      *error = std::string("eval of ") + url + " failed: " +
               message.substr(0, 100);
    return false;
  }
  return true;
}

const char kInjectedScript[] =
#include "home_inject_js.inc"
    ;

const char kDiagPrelude[] =
#include "diag_prelude_js.inc"
    ;

const char *presence_name() {
  switch (AniketosTheme::CustomizationOn() ? g_settings.home_presence_dot : 0) {
  case 1:
    return "online";
  case 2:
    return "busy";
  case 3:
    return "appearOffline";
  default:
    return "";
  }
}

std::string tabs_config(bool home) {
  std::string out = "[";
  bool first = true;
  if (home) {
    for (const HomeTabsStore::TabView &tab : HomeTabsStore::Tabs(true)) {
      if (!first)
        out += ",";
      first = false;
      const std::string caption = HomeTabs::Caption(tab.icon, tab.name);
      out += "{id: " + JsString(tab.space) + ", caption: " + JsString(caption) +
             ", label: " + JsString(tab.name) +
             ", limit: " + std::to_string(tab.limit) +
             ", slot: " + std::to_string(tab.slot) + "}";
    }
  }
  out += "]";
  return out;
}

std::string home_script_config(bool home) {
  std::string games_name;
  std::string games_icon;
  std::string media_name;
  std::string media_icon;
  HomeTabs::ScriptCaption(HomeTabs::StockTab::Games, &games_name, &games_icon);
  HomeTabs::ScriptCaption(HomeTabs::StockTab::Media, &media_name, &media_icon);
  std::string tab_order = "[";
  bool first_order = true;
  for (const std::string &token : HomeTabsStore::TabOrder()) {
    if (!first_order)
      tab_order += ",";
    first_order = false;
    const std::string space =
        token == "game" || token == "media" ? token : "aniketos-" + token;
    tab_order += JsString(space);
  }
  tab_order += "]";
  std::string hidden = "[";
  bool first_hidden = true;
  if (!HomeTabsStore::StockVisible(HomeTabsStore::StockRow::Games)) {
    hidden += JsString("game");
    first_hidden = false;
  }
  if (!HomeTabsStore::StockVisible(HomeTabsStore::StockRow::Media)) {
    if (!first_hidden)
      hidden += ",";
    hidden += JsString("media");
  }
  hidden += "]";
  return std::string("globalThis.__aniketosConfig = {app: ") +
         (home ? "'home'" : "'control-center'") +
         ", tabs: " + tabs_config(home) +
         ", tabOrder: " + (home ? tab_order : std::string("[]")) +
         ", hiddenTabs: " + (home ? hidden : std::string("[]")) +
         ", tabsWatch: " + (home ? "true" : "false") +
         ", icon: " + JsString(home ? AniketosIconPath() : "") +
         ", glyph: " + JsString(home ? HenButtonGlyph() : "") +
         ", presence: " + JsString(presence_name()) +
         ", clock: " + ShellClock::ScriptConfig() +
         ", stockCaptions: {game: [" + JsString(games_name) + ", " +
         JsString(games_icon) + "], media: [" + JsString(media_name) + ", " +
         JsString(media_icon) + "]}" +
         ", tileRounding: " +
         std::to_string(home ? AniketosTheme::TileRoundingPercent() : -1) +
         ", webTiles: " + WebTiles::HomeState() +
         ", gameIcons: " + GameIcons::ScriptConfig() + "};";
}

bool scripts_allowed() { return !s_disabled && !if_exists(kOff); }

void read_left_out_script() {
  const int fd = open(kPending, O_RDONLY);
  if (fd < 0)
    return;
  char url[sizeof(s_left_out_script)] = {};
  const ssize_t length = read(fd, url, sizeof(url) - 1);
  close(fd);
  if (length > 0 && std::strcmp(url, kHomeScriptUrl) != 0)
    std::memcpy(s_left_out_script, url, sizeof(url));
}

template <typename BuildConfig>
bool inject(MonoObject *executor, const std::string &app,
            BuildConfig build_config, const char *config_url,
            const char *script, const char *script_url, bool with_diag = true) {
  Diag::Scope scope("ScriptInjector");
  const std::string what = std::string(script_url) + " in " + app.substr(0, 48);
  if (std::strcmp(script_url, s_left_out_script) == 0) {
    Diag::Note(Diag::Kind::Script, what.c_str(), false,
               "left out: ShellUI died injecting it at the last start",
               "ScriptInjector");
    return false;
  }
  const int fd = open(kPending, O_WRONLY | O_CREAT | O_TRUNC, 0644);
  if (fd >= 0) {
    (void)write(fd, script_url, std::strlen(script_url));
    close(fd);
  }
  const std::string config = build_config();
  std::string error;
  if (with_diag && !eval(executor, kDiagPrelude, "aniketos-diag.js", &error))
    Diag::Note(Diag::Kind::Script, "aniketos-diag.js", false, error,
               "ScriptInjector");
  error.clear();
  const bool ok = eval(executor, config.c_str(), config_url, &error) &&
                  eval(executor, script, script_url, &error);
  unlink(kPending);
  Diag::Note(Diag::Kind::Script, what.c_str(), ok, error, "ScriptInjector");
  return ok;
}

void run_script_hook(MonoObject *executor, MonoObject *bundle) {
  MonoMethod *name_getter =
      mono_class_get_method_from_name(s_executor_class, "get_Name", 0);
  MonoObject *exception = nullptr;
  MonoObject *name = name_getter
                         ? mono_runtime_invoke(name_getter, executor, nullptr,
                                               &exception)
                         : nullptr;
  const std::string app =
      exception || !name
          ? std::string()
          : Mono_to_String(reinterpret_cast<MonoString *>(name));
  const auto is_app = [&app](const char *bundle_name) {
    return app.find(bundle_name) != std::string::npos;
  };
  bool injected = false;
  const bool home = is_app("rnps-home");
  const bool control_center = is_app("rnps-control-center");
  if (home) {
    shellui_note_home_start();
    note_app_start(s_home_starts, "Home");
  } else if (control_center) {
    shellui_note_control_center_start();
    note_app_start(s_control_center_starts, "Control Center");
  }
  if (is_app("rnps-notification-overlay"))
    shellui_note_overlay_start();
  if (scripts_allowed() && ((home && HomeRows::Ready()) || control_center)) {
    {
      std::lock_guard<std::mutex> lock(s_state_mutex);
      Unconfirmed next = s_unconfirmed;
      ++next.count;
      if (next.count >= kUnconfirmedStartsAllowed) {
        next.left = next.pause;
        next.pause = std::min(next.pause * 2, kPauseMax);
      }
      s_unconfirmed = next;
      write_unconfirmed(next);
    }
    injected = inject(
        executor, app, [=] { return home_script_config(home); },
        "aniketos-config.js", kInjectedScript, kHomeScriptUrl);
    std::lock_guard<std::mutex> lock(s_state_mutex);
    if (injected)
      (home ? s_home_starts : s_control_center_starts).unconfirmed = true;
    else {
      unlink(kUnconfirmed);
      s_unconfirmed = {};
    }
  }
  if (home)
    HomeTabsStore::SetHome(injected);
  const bool browser = is_app("rnps-action-cards");
  if (browser)
    note_app_start(s_browser_starts, "The action cards", s_browser_disabled);
  if (browser && !s_browser_disabled && scripts_allowed()) {
    const bool browser_injected =
        inject(executor, app, WebTiles::ScriptConfig, "aniketos-web-config.js",
               WebTiles::InjectedScript(), "aniketos-web.js");
    std::lock_guard<std::mutex> lock(s_state_mutex);
    s_browser_starts.unconfirmed = browser_injected;
  }
  if (scripts_allowed() && X5Guard::Enabled(X5Guard::Shield::PsnBlocker) &&
      X5Guard::PsnShield::WantsApp(app))
    inject(executor, app,
           [&app] { return X5Guard::PsnShield::ScriptConfig(app); },
           "aniketos-x5guard-psn-config.js",
           X5Guard::PsnShield::InjectedScript(), "aniketos-x5guard-psn.js");
  if (scripts_allowed() && g_settings.aniketoshen_game_opts &&
      is_app("rnps-trophy"))
    inject(executor, app, TrophyTools::ScriptConfig,
           "aniketos-trophy-config.js", TrophyTools::InjectedScript(),
           "aniketos-trophy.js");
  if (scripts_allowed() && g_settings.aniketoshen_game_opts &&
      is_app("rnps-content-information"))
    inject(executor, app, ContentInfo::ScriptConfig, "aniketos-info-config.js",
           ContentInfo::InjectedScript(), "aniketos-info.js", false);
  const bool folder_home = home && HomeRows::Ready();
  const bool folder_library = is_app("rnps-library");
  if (scripts_allowed() && (folder_home || folder_library))
    Folders::ArmApp(executor, app, folder_home);
  X5Guard::Dumper::SetLoadingApp(&app);
  if (s_run_script_original)
    s_run_script_original(executor, bundle);
  X5Guard::Dumper::SetLoadingApp(nullptr);
  if (scripts_allowed() && (folder_home || folder_library))
    Folders::InjectApp(executor, app, folder_home);
  if (injected && homeui_top_nav_patched())
    (void)eval(executor, "globalThis.__aniketosConfig.icon = '';",
               "aniketos-icon.js");
}

template <typename Detour>
bool hook_executor(MonoImage *react_pui, const char *method, int parameters,
                   Detour detour, Detour *original) {
  const uint64_t address =
      s_executor_class ? Get_Address_of_Method(react_pui, s_executor_class,
                                               method, parameters)
                       : 0;
  const bool ok =
      address && InstallDetour(address, reinterpret_cast<void *>(detour),
                               reinterpret_cast<void **>(original));
  std::string detail;
  if (!ok) {
    if (!s_executor_class)
      detail = "no script executor class found";
    else if (!address)
      detail = "class found, method not found";
    else
      detail = "method found, detour not installed";
  }
  Diag::Note(
      Diag::Kind::Method,
      (s_executor_name + "." + method + "/" + std::to_string(parameters))
          .c_str(),
      ok, detail);
  return ok;
}

void find_executor(MonoImage *react_pui) {
  for (size_t i = 0; i < std::size(kExecutorNames); ++i) {
    const char *name = kExecutorNames[i];
    std::optional<Diag::Probe> probe;
    if (i + 1 < std::size(kExecutorNames))
      probe.emplace();
    s_executor_class = mono_class_from_name(react_pui, kExecutorNamespace, name);
    Diag::Note(Diag::Kind::Class,
               (std::string(kExecutorNamespace) + "." + name).c_str(),
               s_executor_class != nullptr,
               "mono_class_from_name: not in ReactPUI");
    if (s_executor_class) {
      s_executor_name = name;
      return;
    }
  }
}

void find_eval() {
  if (!s_executor_class)
    return;
  const std::string what = s_executor_name + ".EvalScript/";
  {
    Diag::Probe probe;
    MonoMethod *two =
        AniketosUI::Reflect::DeclaredMethod(s_executor_class, "EvalScript", 2);
    const bool shape = AniketosUI::Reflect::HasSignature(
        two, {"System.String", "System.String"});
    if (Diag::Note(Diag::Kind::Method, (what + "2").c_str(), shape,
                   two ? "not (string, string)" : "not declared")) {
      s_eval_method = two;
      return;
    }
  }
  MonoMethod *three =
      AniketosUI::Reflect::DeclaredMethod(s_executor_class, "EvalScript", 3);
  const bool shape = AniketosUI::Reflect::HasSignature(
      three, {"System.String", "System.String", "System.Boolean"});
  if (Diag::Note(Diag::Kind::Method, (what + "3").c_str(), shape,
                 three ? "not (string, string, bool)"
                       : "neither /2 nor /3 declared"))
    s_eval_method = three;
}

}

void NoteRequestedReload(const char *title_id) {
  if (!title_id)
    return;
  std::lock_guard<std::mutex> lock(s_state_mutex);
  if (std::strcmp(title_id, "NPXS40002") == 0)
    s_home_starts.unconfirmed = false;
  else if (std::strcmp(title_id, "NPXS40003") == 0)
    s_control_center_starts.unconfirmed = false;
}

bool HomeAlive() {
  return s_home_alive.load(std::memory_order_acquire);
}

const char *PresenceName() { return presence_name(); }

std::string PresenceStateFields() {
  return "\"presence\":" + JsString(presence_name());
}

bool Eval(MonoObject *executor, const char *source, const char *url) {
  if (!executor || !source || !url)
    return false;
  std::string error;
  const bool ok = eval(executor, source, url, &error);
  if (!ok)
    Diag::Note(Diag::Kind::Script, url, false, error, "ScriptInjector");
  return ok;
}

void Install(MonoImage *react_pui) {
  Diag::Scope scope("ScriptInjector");
  if (!react_pui) {
    Diag::FeatureOff("ScriptInjector",
                     "ReactPUI image missing; no page script goes in");
    return;
  }
  if (s_run_script_original)
    return;
  s_home_alive.store(false, std::memory_order_release);
  s_unconfirmed = read_unconfirmed();
  if (if_exists(kPending)) {
    read_left_out_script();
    unlink(kPending);
  }
  if (s_unconfirmed.count >= kUnconfirmedStartsAllowed &&
      s_unconfirmed.left > 0) {
    s_disabled = true;
    --s_unconfirmed.left;
    write_unconfirmed(s_unconfirmed);
    Diag::FeatureOff(
        "ScriptInjector",
        std::to_string(s_unconfirmed.count) +
            " starts in a row never confirmed the Home script; scripts out "
            "for this start (" +
            std::to_string(s_unconfirmed.left) + " more)");
  }
  find_executor(react_pui);
  find_eval();
  const bool run_hooked = hook_executor(react_pui, "RunScript", 1,
                                        run_script_hook, &s_run_script_original);
  const bool log_hooked = hook_executor(react_pui, "ConsoleLog", 4,
                                        console_log_hook,
                                        &s_console_log_original);
  if (run_hooked)
    Folders::AdoptOrReleaseApps();
  if (!run_hooked)
    Diag::FeatureOff("ScriptInjector",
                     "RunScript not hooked; no page script goes in");
  else if (!log_hooked)
    Diag::FeatureOff("ScriptInjector",
                     "ConsoleLog not hooked; scripts run but nothing they "
                     "report arrives (menus, alive, diag)");
}

}
