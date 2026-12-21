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

#pragma once

#ifdef __cplusplus
extern "C++" {

#include <aniketos/distribution.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <ctime>
#include <mutex>
#include <string>

namespace aniketos {

inline constexpr const char *kConfigPathPrimary = ANIKETOS_DIST_CONFIG_PATH;
inline constexpr const char *kConfigPathShellui =
    ANIKETOS_DIST_USER_CONFIG_PATH;
inline constexpr const char *kLegacyConfigPathPrimary =
    ANIKETOS_DIST_LEGACY_CONFIG_PATH;
inline constexpr const char *kLegacyConfigPathShellui =
    ANIKETOS_DIST_LEGACY_USER_CONFIG_PATH;

inline constexpr const char *kGameMenuOptionsKey = "show_aniketoshen_options";
inline constexpr const char *kLegacyGameMenuOptionsKey =
    "show_onionhen_options";

inline constexpr int kSettingsSchemaVersion = 1;
inline constexpr int kUiLanguageSystem = 0;
inline constexpr int kUiLanguageZhHans = 1;
inline constexpr int kUiLanguageEn = 2;
inline constexpr int kUiLanguageAr = 3;
inline constexpr int kUiLanguageZhHant = 4;
inline constexpr int kUiLanguageJa = 5;
inline constexpr int kUiLanguageFr = 6;
inline constexpr int kUiLanguageDe = 7;
inline constexpr int kUiLanguageKo = 8;
inline constexpr int kUiLanguageEs = 9;
inline constexpr int kUiLanguagePtBr = 10;
inline constexpr int kUiLanguageIt = 11;
inline constexpr int kUiLanguageRu = 12;
inline constexpr int kUiLanguagePl = 13;
inline constexpr int kUiLanguageTh = 14;

inline constexpr int kStartupOpenNone = 0;
inline constexpr int kStartupOpenHomeMenu = 1;

inline constexpr int kCheatsMirrorAuto = 0;
inline constexpr int kCheatsMirrorGithub = 1;
inline constexpr int kCheatsMirrorCnb = 2;

inline constexpr int kOverlayAlignLeft = 0;
inline constexpr int kOverlayAlignCenter = 1;
inline constexpr int kOverlayAlignRight = 2;

inline constexpr int kOverlayMetricCount = 6;
inline constexpr int kOverlayMetricFps = 0;
inline constexpr int kOverlayMetricCpu = 1;
inline constexpr int kOverlayMetricGpu = 2;
inline constexpr int kOverlayMetricMemory = 3;
inline constexpr int kOverlayMetricIp = 4;
inline constexpr int kOverlayMetricFan = 5;

inline constexpr int kOverlayFontSmall = 0;
inline constexpr int kOverlayFontMedium = 1;
inline constexpr int kOverlayFontLarge = 2;

inline constexpr int kOverlayFontPtSmall = 14;
inline constexpr int kOverlayFontPtMedium = 18;
inline constexpr int kOverlayFontPtLarge = 24;

inline constexpr std::array<int, kOverlayMetricCount> kOverlayOrderDefault = {
    kOverlayMetricFps, kOverlayMetricCpu, kOverlayMetricGpu,
    kOverlayMetricMemory, kOverlayMetricIp, kOverlayMetricFan};

inline int overlay_font_pt(int font_size) {
  if (font_size == kOverlayFontSmall) {
    return kOverlayFontPtSmall;
  }
  if (font_size == kOverlayFontLarge) {
    return kOverlayFontPtLarge;
  }
  return kOverlayFontPtMedium;
}

inline const char *overlay_font_size_name(int font_size) {
  if (font_size == kOverlayFontSmall) {
    return "small";
  }
  if (font_size == kOverlayFontLarge) {
    return "large";
  }
  return "medium";
}

inline const char *overlay_metric_name(int metric) {
  switch (metric) {
  case kOverlayMetricCpu:
    return "cpu";
  case kOverlayMetricGpu:
    return "gpu";
  case kOverlayMetricMemory:
    return "memory";
  case kOverlayMetricIp:
    return "ip";
  case kOverlayMetricFan:
    return "fan";
  case kOverlayMetricFps:
  default:
    return "fps";
  }
}

inline void
overlay_normalize_order(std::array<int, kOverlayMetricCount> &order) {
  bool seen[kOverlayMetricCount] = {};
  std::array<int, kOverlayMetricCount> out{};
  int count = 0;
  for (int metric : order) {
    if (metric < 0 || metric >= kOverlayMetricCount || seen[metric]) {
      continue;
    }
    seen[metric] = true;
    out[count++] = metric;
  }
  for (int metric = 0; metric < kOverlayMetricCount; ++metric) {
    if (!seen[metric]) {
      out[count++] = metric;
    }
  }
  order = out;
}

inline int overlay_metric_position(
    const std::array<int, kOverlayMetricCount> &order, int metric) {
  for (int i = 0; i < kOverlayMetricCount; ++i) {
    if (order[i] == metric) {
      return i + 1;
    }
  }
  return metric + 1;
}

inline void overlay_move_metric(std::array<int, kOverlayMetricCount> &order,
                                int metric, int position_1based) {
  overlay_normalize_order(order);
  if (metric < 0 || metric >= kOverlayMetricCount) {
    return;
  }
  int from = 0;
  while (from < kOverlayMetricCount && order[from] != metric) {
    ++from;
  }
  int to = position_1based - 1;
  if (to < 0) {
    to = 0;
  }
  if (to >= kOverlayMetricCount) {
    to = kOverlayMetricCount - 1;
  }
  if (from >= kOverlayMetricCount || from == to) {
    return;
  }
  const int id = order[from];
  if (from < to) {
    for (int i = from; i < to; ++i) {
      order[i] = order[i + 1];
    }
  } else {
    for (int i = from; i > to; --i) {
      order[i] = order[i - 1];
    }
  }
  order[to] = id;
}

inline constexpr int kFanThresholdMinCelsius = 50;
inline constexpr int kFanThresholdMaxCelsius = 95;
inline constexpr int kFanAutomaticThresholdCelsius = 95;
inline constexpr int kRestModeDelayMinSeconds = 0;
inline constexpr int kRestModeDelayMaxSeconds = 255;
inline constexpr int kRestModeDelayDefaultSeconds = 10;

inline int clamp_fan_threshold(int celsius) {
  if (celsius < kFanThresholdMinCelsius) {
    return kFanThresholdMinCelsius;
  }
  if (celsius > kFanThresholdMaxCelsius) {
    return kFanThresholdMaxCelsius;
  }
  return celsius;
}

inline constexpr std::size_t kMaxAppJailbreakExactTitleIds = 20;
inline constexpr std::size_t kMaxAppJailbreakTitleIdPrefixes = 20;

struct AppJailbreakAllowlist {
  std::array<std::string, kMaxAppJailbreakExactTitleIds> exact_title_ids = {
      "ITEM00001", "NPXS39041", "PKGI13337", "PKGI12345", "TOOL00001"};
  std::size_t exact_title_id_count = 5;

  std::array<std::string, kMaxAppJailbreakTitleIdPrefixes>
      title_id_prefixes = {"LAPY"};
  std::size_t title_id_prefix_count = 1;
};

struct Settings {
  int startup_open_after_load = kStartupOpenNone;

  uint64_t rest_mode_delay_seconds = kRestModeDelayDefaultSeconds;

  int cheats_mirror = kCheatsMirrorAuto;
  bool cheats_visual_menu = false;
  int cheats_visual_render = 0;
  bool app_jailbreak_enabled = true;
  bool debug_app_jb_msg = false;
  bool pluginloader_notify = true;
  AppJailbreakAllowlist app_jailbreak_allowlist{};

  bool display_tids = false;
  bool aniketoshen_game_opts = true;

  bool enable_fan_speed = false;
  int fan_threshold = 82;

  bool overlay_enabled = true;
  bool overlay_background = true;
  bool overlay_ram = true;
  bool overlay_cpu = true;
  bool overlay_gpu = true;
  bool overlay_fps = true;
  bool overlay_ip = false;
  bool overlay_fan = false;
  bool all_cpu_usage = false;
  int overlay_pos = 0;
  int overlay_align = kOverlayAlignCenter;
  int overlay_font_size = kOverlayFontMedium;
  std::array<int, kOverlayMetricCount> overlay_order = kOverlayOrderDefault;

  int cheats_shortcut_opt = 0;
  int toolbox_shortcut_opt = 0;

  bool kstuff_autoload = false;
  bool payload_autostart_enabled = false;

  bool services_ftpsrv = false;
  bool services_klogsrv = false;
  bool services_websrv = false;
  bool services_shsrv = false;
  bool services_gdbsrv = false;
  bool services_rpcsrv = false;
  bool mounts_external = false;

  bool update_auto_check = true;

  int ui_lang = kUiLanguageSystem;

  std::string account_override_id;

  bool reports_send = true;

#define ANIKETOS_SHELL_SETTING_BOOL(name, def) bool name = def;
#define ANIKETOS_SHELL_SETTING_INT(name, def) int name = def;
#define ANIKETOS_SHELL_SETTING_FLOAT(name, def) float name = def;
#define ANIKETOS_SHELL_SETTING_STRING(name, def) std::string name = def;
#include <aniketos/shell_menu_settings.def>
#undef ANIKETOS_SHELL_SETTING_BOOL
#undef ANIKETOS_SHELL_SETTING_INT
#undef ANIKETOS_SHELL_SETTING_FLOAT
#undef ANIKETOS_SHELL_SETTING_STRING

  int schema_version = kSettingsSchemaVersion;
};

class SettingsStore {
public:
  SettingsStore() = default;
  explicit SettingsStore(const Settings &s) : s_(s) {}

  Settings snapshot() const {
    std::lock_guard<std::mutex> lock(mu_);
    return s_;
  }

  void store(const Settings &s) {
    std::lock_guard<std::mutex> lock(mu_);
    s_ = s;
  }

  template <typename Fn>
  Settings update(Fn &&fn) {
    std::lock_guard<std::mutex> lock(mu_);
    fn(s_);
    return s_;
  }

private:
  mutable std::mutex mu_;
  Settings s_{};
};

bool settings_load(Settings *out);

struct SettingsPaths {
  const char *primary = kConfigPathPrimary;
  const char *shellui = kConfigPathShellui;
  const char *legacy_primary = kLegacyConfigPathPrimary;
  const char *legacy_shellui = kLegacyConfigPathShellui;
};

bool settings_load_from(const SettingsPaths &paths, Settings *out);
bool settings_load_file(const char *path, Settings *out);
bool settings_save_file(const char *path, const Settings &in);

const char *language_name(int ui_lang);

std::string settings_serialize(const Settings &in);

bool settings_save(const Settings &in);

bool settings_ensure_default();

const char *settings_last_loaded_path();

time_t settings_config_newest_mtime();

bool settings_config_is_newer_than(time_t since);

}

}
#endif
