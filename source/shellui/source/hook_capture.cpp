/* Copyright (C) 2025 OnionHEN / LightningMods */

#include "debug_settings_route_runtime.hpp"
#include "hooked_funcs.hpp"

static bool handle_capture_shortcut() {
  if (g_settings.cheats_shortcut_opt == CHEATS_LONG_SHARE) {
    GoToURI("OnionHEN?Cheats");
    return true;
  }
  if (g_settings.toolbox_shortcut_opt == TOOLBOX_LONG_SHARE) {
    GoToURI(shellui_debug_settings_toolbox_uri());
    return true;
  }
  return false;
}

void CaptureScreen_old(MonoObject *inst, int userId, long deviceId, int capType,
                       MonoObject *capInfo) {
  if (!shellui_hooks_are_ready()) {
    if (CaptureScreen_orig_old)
      CaptureScreen_orig_old(inst, userId, deviceId, capType, capInfo);
    return;
  }

  if (handle_capture_shortcut())
    return;
  CaptureScreen_orig_old(inst, userId, deviceId, capType, capInfo);
}

void CaptureScreen_new(MonoObject *inst, int userId, long deviceId, int capType,
                       MonoString *format, MonoObject *capInfo) {
  if (!shellui_hooks_are_ready()) {
    if (CaptureScreen_orig_new)
      CaptureScreen_orig_new(inst, userId, deviceId, capType, format, capInfo);
    return;
  }

  if (handle_capture_shortcut())
    return;
  CaptureScreen_orig_new(inst, userId, deviceId, capType, format, capInfo);
}

void OnShareButton(MonoObject *data) {
  if (!shellui_hooks_are_ready()) {
    if (OnShareButton_orig)
      OnShareButton_orig(data);
    return;
  }

  if (g_settings.cheats_shortcut_opt == CHEATS_SINGLE_SHARE) {
    GoToURI("OnionHEN?Cheats");
    return;
  }
  if (g_settings.toolbox_shortcut_opt == TOOLBOX_SINGLE_SHARE) {
    GoToURI(shellui_debug_settings_toolbox_uri());
    return;
  }

  OnShareButton_orig(data);
}
