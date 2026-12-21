#include "aniketos_shell/core/menu_host.hpp"

#include "aniketos_shell/core/host_scene.hpp"
#include "aniketos_shell/games/cheats_menu.hpp"
#include "aniketos_shell/hardware/telemetry.hpp"
#include "aniketos_shell/input/pad_reader.hpp"
#include "aniketos_shell/shell_menu/shell_menu.hpp"
#include "aniketos_shell/system_ui/pin_lock.hpp"
#include "aniketos_ui/monotonic_clock.hpp"
#include "hooked_funcs.hpp"
#include "x5guard/diag.hpp"

#include <cstdint>
#include <cstring>

namespace AniketosShell {
namespace {

constexpr uint64_t kResolveIntervalFrames = 30;
constexpr uint64_t kBigAppQueryIntervalMs = 250;

HostScene s_scene;
HostSnapshot s_host{};
uint64_t s_tick_count = 0;
bool s_initialized = false;
bool s_game_session_active = false;
bool s_big_app_running = false;
uint64_t s_big_app_query_ms = 0;
uint64_t s_last_resolve_tick = 0;

void tick_cheats_menu() {
  (void)Input::ConsumeToggleRequest();
  const bool cheats_requested = Input::ConsumeCheatsToggleRequest();
  const uint32_t buttons_down = Input::ConsumeButtonsDown();
  const uint32_t buttons_repeated = Input::ConsumeRepeatedButtons();
  Input::SetMenuCapturing(
      CheatsMenu::Tick(cheats_requested, buttons_down, buttons_repeated));
}

void attach_menu() {
  if (!s_host.root)
    return;
  ShellMenu::Show();
}

void publish_host(const HostSnapshot &next) {
  const bool changed = next.root != s_host.root || next.scene != s_host.scene ||
                       !s_host.path || !next.path ||
                       std::strcmp(next.path, s_host.path) != 0;
  if (!changed)
    return;

  s_host = next;
  ShellMenu::BindHost(s_host.root);

  if (ShellMenu::IsVisible())
    attach_menu();
}

void resolve_host() {
  HostSnapshot next{};
  if (s_scene.Resolve(next)) {
    publish_host(next);
    return;
  }
  if (s_host.root)
    publish_host({});
}

void toggle_now() {
  if (!s_host.root)
    resolve_host();
  ShellMenu::Toggle();
}

void request_toggle() {
  if (ShellMenu::IsVisible())
    toggle_now();
  else
    PinLock::Require(toggle_now);
}

}

bool Initialize(MonoImage *app_system, MonoImage *pui) {
  if (s_initialized)
    return true;
  ShellMenu::Initialize();
  if (!s_scene.Initialize(app_system, pui)) {
    X5Guard::Diag::FeatureOff("ShellMenu",
                              "host scene classes not resolved (see HostScene)");
    return false;
  }

  s_initialized = true;
  return true;
}

void Tick() {
  X5Guard::Diag::Scope scope("ShellMenu");
  if (!s_initialized)
    return;

  const uint64_t now_ms = AniketosUI::MonotonicMs();
  if (!s_big_app_query_ms ||
      now_ms - s_big_app_query_ms >= kBigAppQueryIntervalMs) {
    s_big_app_query_ms = now_ms;
    s_big_app_running = sceSystemServiceGetAppIdOfRunningBigApp &&
                        sceSystemServiceGetAppIdOfRunningBigApp() >= 0;
  }

  const FocusLayer focus =
      s_big_app_running ? CurrentFocusLayer() : FocusLayer::Unknown;
  if (s_big_app_running && focus != FocusLayer::TopMenu &&
      focus != FocusLayer::ShellApp) {
    if (!s_game_session_active) {
      s_host = {};
      ShellMenu::EnterGameSession();
      s_game_session_active = true;
      Input::SetMenuCapturing(false);
    }
    tick_cheats_menu();
    return;
  }

  (void)Input::ConsumeCheatsToggleRequest();
  if (s_game_session_active) {
    CheatsMenu::Close();
    ShellMenu::LeaveGameSession();
    s_game_session_active = false;
    Input::SetMenuCapturing(false);
  }

  Telemetry::ReportShellFrame();
  ++s_tick_count;

  if (!s_host.root ||
      s_tick_count - s_last_resolve_tick >= kResolveIntervalFrames) {
    s_last_resolve_tick = s_tick_count;
    resolve_host();
  }

  if (Input::ConsumeToggleRequest())
    request_toggle();
  if (Input::IsIntercepted() && ShellMenu::IsVisible())
    ShellMenu::Hide();

  (void)Input::ConsumeRepeatedButtons();
  const uint32_t buttons_down = Input::ConsumeButtonsDown();
  if (buttons_down)
    ShellMenu::HandleInput(buttons_down);

  ShellMenu::Tick();
  Input::SetMenuCapturing(ShellMenu::IsVisible());
}

MonoObject *HostRoot() { return s_host.root; }

bool ShouldSuppressShellInput() { return Input::IsMenuCapturing(); }

bool FilterPad(GamePadData &data) {
  if (!ShouldSuppressShellInput())
    return false;
  data.Buttons = None;
  data.ButtonsPrev = None;
  data.ButtonsDown = None;
  data.ButtonsUp = None;
  data.AnalogLeftX = 0.0f;
  data.AnalogLeftY = 0.0f;
  data.AnalogRightX = 0.0f;
  data.AnalogRightY = 0.0f;
  return true;
}

}
