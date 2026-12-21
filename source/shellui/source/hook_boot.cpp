/* Copyright (C) 2025 OnionHEN / LightningMods */

#include "aniketos_shell/controller/controller_tools.hpp"
#include "aniketos_shell/core/boot_uri.hpp"
#include "aniketos_shell/core/menu_host.hpp"
#include "aniketos_shell/folders/folders.hpp"
#include "aniketos_shell/input/mouse_control.hpp"
#include "debug_settings_route_runtime.hpp"
#include "hooked_funcs.hpp"
#include "payload_center.hpp"
#include "shellui_state.hpp"

#include <chrono>
#include <string>

namespace {

constexpr const char kHomeTopNavUri[] = "OnionHEN?NavUI=1";
constexpr const char kLegacyHomeTopNavUri[] = "OnionHEN?NavUI";
constexpr auto kLongPressDuration = std::chrono::milliseconds(1000);

bool is_home_top_nav_uri(const std::string &uri) {
  return uri == kHomeTopNavUri || uri == kLegacyHomeTopNavUri;
}

bool handle_common_boot_uri(const std::string &uri) {
  if (uri == "OnionHEN?Cheats") {
    g_ui.cheats_shortcut_activated = true;
    return true;
  }
  if (uri == "OnionHEN?Cheats_not_open") {
    g_ui.cheats_shortcut_activated_not_open = true;
    return true;
  }
  if (uri == "OnionHEN?DL_UPDATE")
    return true;
  return is_home_top_nav_uri(uri);
}

struct LongPressState {
  bool pressed = false;
  bool triggered = false;
  std::chrono::steady_clock::time_point press_start{};

  bool update(bool held) {
    if (!held) {
      pressed = false;
      triggered = false;
      return false;
    }

    const auto now = std::chrono::steady_clock::now();
    if (!pressed) {
      pressed = true;
      press_start = now;
      triggered = false;
      return false;
    }

    if (!triggered && now - press_start >= kLongPressDuration) {
      triggered = true;
      return true;
    }
    return false;
  }
};

bool is_cheats_shortcut_held(const GamePadData &pad) {
  switch (g_settings.cheats_shortcut_opt) {
  case R3_L3:
    return (pad.Buttons & R3) != 0 && (pad.Buttons & L3) != 0 &&
           !(g_settings.cheats_visual_menu && (pad.Buttons & L1) != 0);
  case L2_TRIANGLE:
    return (pad.Buttons & L2) != 0 && (pad.Buttons & Triangle) != 0;
  case LONG_OPTIONS:
    return (pad.Buttons & Option) != 0;
  default:
    return false;
  }
}

bool is_toolbox_shortcut_held(const GamePadData &pad) {
  return g_settings.toolbox_shortcut_opt == L2_R3 &&
         (pad.Buttons & L2) != 0 && (pad.Buttons & R3) != 0;
}

}

bool uri_boot_hook(MonoString *uri, int opt, MonoString *titleIdForBootAction) {
  if (!shellui_hooks_are_ready())
    return boot_orig ? boot_orig(uri, opt, titleIdForBootAction) : false;

  const std::string uri_string = Mono_to_String(uri);
  if (BootUri::Handle(uri_string, is_home_top_nav_uri(uri_string), opt))
    return true;
  if (handle_common_boot_uri(uri_string)) {
    return boot_orig(
        mono_string_new(Root_Domain, shellui_debug_settings_toolbox_uri()), opt,
        titleIdForBootAction);
  }

  const std::string rewritten =
      shellui_rewrite_debug_settings_route(uri_string);
  if (rewritten != uri_string) {
    return boot_orig(mono_string_new(Root_Domain, rewritten.c_str()), opt,
                     titleIdForBootAction);
  }

  return boot_orig(uri, opt, titleIdForBootAction);
}

bool uri_boot_hook_2(MonoString *uri, int opt) {
  if (!shellui_hooks_are_ready())
    return boot_orig_2 ? boot_orig_2(uri, opt) : false;

  const std::string original_uri = Mono_to_String(uri);
  if (BootUri::Handle(original_uri, is_home_top_nav_uri(original_uri), opt))
    return true;
  if (handle_common_boot_uri(original_uri)) {
    return boot_orig_2(
        mono_string_new(Root_Domain,
                        shellui_debug_settings_toolbox_uri_simple()),
        opt);
  }

  const std::string rewritten =
      shellui_rewrite_debug_settings_route(original_uri);
  if (rewritten != original_uri)
    return boot_orig_2(mono_string_new(Root_Domain, rewritten.c_str()), opt);

  return boot_orig_2(uri, opt);
}

GamePadData GetData_hook(int deviceIndex) {
  if (!shellui_hooks_are_ready())
    return GetData ? GetData(deviceIndex) : GamePadData{};

  static LongPressState cheats_hold[8];
  static LongPressState toolbox_hold[8];
  const int pad_index =
      deviceIndex >= 0 && deviceIndex < 8 ? deviceIndex : 0;
  LongPressState &cheats = cheats_hold[pad_index];
  LongPressState &toolbox = toolbox_hold[pad_index];

  GamePadData result = GetData(deviceIndex);
  controller_tick();

  if (AniketosShell::FilterPad(result)) {
    cheats.update(false);
    toolbox.update(false);
    return result;
  }
  if (aniketos::shellui::payload_center::filter_autostart_pad(result)) {
    cheats.update(false);
    toolbox.update(false);
    return result;
  }
  if (folder_sort_filter_pad(result))
    return result;

  if (g_settings.cheats_shortcut_opt != CHEATS_SC_OFF) {
    const bool held = is_cheats_shortcut_held(result);
    if (cheats.update(held))
      GoToURI("OnionHEN?Cheats");
    if (held)
      result.Buttons = None;
  } else {
    cheats.update(false);
  }

  if (g_settings.toolbox_shortcut_opt != TOOLBOX_SC_OFF) {
    const bool held = is_toolbox_shortcut_held(result);
    if (toolbox.update(held))
      GoToURI(shellui_debug_settings_toolbox_uri());
    if (held)
      result.Buttons = None;
  } else {
    toolbox.update(false);
  }

  MouseControl::FilterPad(result);
  return result;
}
