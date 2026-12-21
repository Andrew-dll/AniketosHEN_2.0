/* Copyright (C) 2025 OnionHEN / LightningMods

This program is free software; you can redistribute it and/or modify it
under the terms of the GNU General Public License as published by the
Free Software Foundation; either version 3, or (at your option) any
later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program; see the file COPYING. If not, see
<http://www.gnu.org/licenses/>.  */

#include "daemon_ops.hpp"
#include "globalconf.hpp"

#include <aniketos/notify.h>
#include <aniketos/notify_i18n.h>
#include <aniketos/settings.hpp>

#include <ctime>
#include <mutex>

extern "C" int sceSystemServiceParamGetInt(int param_id, int *value);

namespace {

constexpr int kSystemLanguageParamId = 1;
constexpr int kFallbackSystemLanguage = 1;

struct SettingsReloadState {
  time_t loaded_mtime = 0;
  time_t failed_mtime = 0;
  bool loaded = false;
  bool failed = false;
};

std::mutex settings_reload_mutex;
SettingsReloadState settings_reload_state;

bool ReloadSettingsLocked(bool force) {
  time_t newest_mtime = aniketos::settings_config_newest_mtime();
  if (!force) {
    if (settings_reload_state.loaded &&
        (newest_mtime == 0 ||
         newest_mtime <= settings_reload_state.loaded_mtime)) {
      settings_reload_state.failed = false;
      return true;
    }
    if (settings_reload_state.failed &&
        newest_mtime == settings_reload_state.failed_mtime) {
      return false;
    }
  }

  const bool previous_fan_override = g_settings.snapshot().enable_fan_speed;
  if (newest_mtime == 0) {
    if (aniketos::settings_ensure_default()) {
      aniketos_notify(true, "notify.settings.created");
    }
    newest_mtime = aniketos::settings_config_newest_mtime();
  }

  aniketos::Settings loaded{};
  const bool loaded_from_file = aniketos::settings_load(&loaded);
  if (!loaded_from_file && newest_mtime != 0) {
    settings_reload_state.failed_mtime = newest_mtime;
    settings_reload_state.failed = true;
    aniketos_notify(true, "notify.settings.read_failed");
    return false;
  }

  g_settings.store(loaded);
  app_jailbreak_set_enabled(loaded.app_jailbreak_enabled);

  if (loaded.enable_fan_speed) {
    (void)set_fan_threshold(loaded.fan_threshold);
  } else if (settings_reload_state.loaded && previous_fan_override) {
    (void)restore_automatic_fan();
  }

  int system_language = kFallbackSystemLanguage;
  if (loaded.ui_lang == aniketos::kUiLanguageSystem) {
    int detected_language = kFallbackSystemLanguage;
    if (sceSystemServiceParamGetInt(kSystemLanguageParamId,
                                    &detected_language) >= 0) {
      system_language = detected_language;
    }
  }
  aniketos_notify_apply_ui_language(loaded.ui_lang, system_language);

  settings_reload_state.loaded_mtime = newest_mtime;
  settings_reload_state.loaded = true;
  settings_reload_state.failed = false;
  return true;
}

}

aniketos::SettingsStore g_settings;

bool LoadSettings(bool force) {
  std::lock_guard<std::mutex> lock(settings_reload_mutex);
  return ReloadSettingsLocked(force);
}

void SettingsNoteDiskWritten() {
  std::lock_guard<std::mutex> lock(settings_reload_mutex);
  (void)ReloadSettingsLocked(true);
}
