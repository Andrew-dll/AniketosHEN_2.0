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

#include <aniketos/distribution.h>
#include <aniketos/settings.hpp>

#include <array>
#include <atomic>
#include <cctype>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <limits>
#include <memory>
#include <mutex>
#include <new>
#include <string>
#include <sys/stat.h>
#include <unistd.h>

#include <ini.h>

namespace aniketos {
namespace {

std::string g_last_loaded_path;
std::atomic<unsigned> g_temp_sequence{0};
std::mutex g_save_mutex;

bool is_regular_file(const char *path) {
  struct stat st {};
  return path && stat(path, &st) == 0 && S_ISREG(st.st_mode);
}

bool equals_ignore_case(const char *a, const char *b) {
  if (!a || !b) {
    return false;
  }
  while (*a && *b) {
    if (std::tolower(static_cast<unsigned char>(*a)) !=
        std::tolower(static_cast<unsigned char>(*b))) {
      return false;
    }
    ++a;
    ++b;
  }
  return *a == '\0' && *b == '\0';
}

const char *ini_get(IniParser *parser, const char *key) {
  return ini_parser_get(parser, key, nullptr);
}

bool parse_bool(const char *s, bool def) {
  if (!s) {
    return def;
  }
  if (equals_ignore_case(s, "true") || equals_ignore_case(s, "yes") ||
      equals_ignore_case(s, "on") || std::strcmp(s, "1") == 0) {
    return true;
  }
  if (equals_ignore_case(s, "false") || equals_ignore_case(s, "no") ||
      equals_ignore_case(s, "off") || std::strcmp(s, "0") == 0) {
    return false;
  }
  return def;
}

bool parse_int_value(const char *text, int *value) {
  if (!text) {
    return false;
  }
  char *end = nullptr;
  errno = 0;
  const long parsed = std::strtol(text, &end, 10);
  if (end == text || *end != '\0' || errno == ERANGE ||
      parsed < std::numeric_limits<int>::min() ||
      parsed > std::numeric_limits<int>::max()) {
    return false;
  }
  *value = static_cast<int>(parsed);
  return true;
}

int parse_int_range(const char *text, int def, int min, int max) {
  int value = 0;
  if (!parse_int_value(text, &value) || value < min || value > max) {
    return def;
  }
  return value;
}

struct LanguageAlias {
  const char *name;
  int language;
};

constexpr LanguageAlias kLanguageAliases[] = {
    {"system", kUiLanguageSystem},
    {"zh-Hant", kUiLanguageZhHant},
    {"zh_hant", kUiLanguageZhHant},
    {"zh-TW", kUiLanguageZhHant},
    {"zh_tw", kUiLanguageZhHant},
    {"zh-HK", kUiLanguageZhHant},
    {"zh_hk", kUiLanguageZhHant},
    {"zh-Hans", kUiLanguageZhHans},
    {"zh_hans", kUiLanguageZhHans},
    {"zh", kUiLanguageZhHans},
    {"en", kUiLanguageEn},
    {"english", kUiLanguageEn},
    {"ar", kUiLanguageAr},
    {"arabic", kUiLanguageAr},
    {"ar-SA", kUiLanguageAr},
    {"ar_sa", kUiLanguageAr},
    {"ja", kUiLanguageJa},
    {"japanese", kUiLanguageJa},
    {"ja-JP", kUiLanguageJa},
    {"ja_jp", kUiLanguageJa},
    {"fr", kUiLanguageFr},
    {"french", kUiLanguageFr},
    {"fr-FR", kUiLanguageFr},
    {"fr_fr", kUiLanguageFr},
    {"francais", kUiLanguageFr},
    {"français", kUiLanguageFr},
    {"de", kUiLanguageDe},
    {"german", kUiLanguageDe},
    {"de-DE", kUiLanguageDe},
    {"de_de", kUiLanguageDe},
    {"deutsch", kUiLanguageDe},
    {"ko", kUiLanguageKo},
    {"korean", kUiLanguageKo},
    {"ko-KR", kUiLanguageKo},
    {"ko_kr", kUiLanguageKo},
    {"es", kUiLanguageEs},
    {"spanish", kUiLanguageEs},
    {"es-ES", kUiLanguageEs},
    {"es_es", kUiLanguageEs},
    {"es-MX", kUiLanguageEs},
    {"es_mx", kUiLanguageEs},
    {"es-419", kUiLanguageEs},
    {"es_419", kUiLanguageEs},
    {"pt-BR", kUiLanguagePtBr},
    {"pt_br", kUiLanguagePtBr},
    {"pt", kUiLanguagePtBr},
    {"portuguese", kUiLanguagePtBr},
    {"pt-PT", kUiLanguagePtBr},
    {"pt_pt", kUiLanguagePtBr},
    {"it", kUiLanguageIt},
    {"italian", kUiLanguageIt},
    {"it-IT", kUiLanguageIt},
    {"it_it", kUiLanguageIt},
    {"italiano", kUiLanguageIt},
    {"ru", kUiLanguageRu},
    {"russian", kUiLanguageRu},
    {"ru-RU", kUiLanguageRu},
    {"ru_ru", kUiLanguageRu},
    {"pl", kUiLanguagePl},
    {"polish", kUiLanguagePl},
    {"pl-PL", kUiLanguagePl},
    {"pl_pl", kUiLanguagePl},
    {"polski", kUiLanguagePl},
    {"th", kUiLanguageTh},
    {"thai", kUiLanguageTh},
    {"th-TH", kUiLanguageTh},
    {"th_th", kUiLanguageTh},
};

int parse_language(const char *s, int def) {
  for (const LanguageAlias &alias : kLanguageAliases) {
    if (equals_ignore_case(s, alias.name)) {
      return alias.language;
    }
  }
  return def;
}

struct LanguageName {
  int value;
  const char *name;
};

constexpr LanguageName kLanguageNames[] = {
    {kUiLanguageZhHans, "zh-Hans"},
    {kUiLanguageEn, "en"},
    {kUiLanguageAr, "ar"},
    {kUiLanguageZhHant, "zh-Hant"},
    {kUiLanguageJa, "ja"},
    {kUiLanguageFr, "fr"},
    {kUiLanguageDe, "de"},
    {kUiLanguageKo, "ko"},
    {kUiLanguageEs, "es"},
    {kUiLanguagePtBr, "pt-BR"},
    {kUiLanguageIt, "it"},
    {kUiLanguageRu, "ru"},
    {kUiLanguagePl, "pl"},
    {kUiLanguageTh, "th"},
};

}

const char *language_name(int ui_lang) {
  for (const LanguageName &entry : kLanguageNames) {
    if (entry.value == ui_lang) {
      return entry.name;
    }
  }
  return "system";
}

namespace {

int parse_startup_open_after_load(const char *s, int def) {
  if (equals_ignore_case(s, "none")) {
    return kStartupOpenNone;
  }
  if (equals_ignore_case(s, "home_menu")) {
    return kStartupOpenHomeMenu;
  }
  return def;
}

const char *startup_open_after_load_name(int page) {
  return page == kStartupOpenHomeMenu ? "home_menu" : "none";
}

int parse_cheats_mirror(const char *s, int def) {
  if (equals_ignore_case(s, "auto")) {
    return kCheatsMirrorAuto;
  }
  if (equals_ignore_case(s, "github")) {
    return kCheatsMirrorGithub;
  }
  if (equals_ignore_case(s, "cnb") || equals_ignore_case(s, "cnb.cool")) {
    return kCheatsMirrorCnb;
  }
  return def;
}

const char *cheats_mirror_name(int mirror) {
  switch (mirror) {
  case kCheatsMirrorGithub:
    return "github";
  case kCheatsMirrorCnb:
    return "cnb";
  case kCheatsMirrorAuto:
  default:
    return "auto";
  }
}

std::string trim_copy(const std::string &value) {
  std::size_t first = 0;
  while (first < value.size() &&
         std::isspace(static_cast<unsigned char>(value[first]))) {
    ++first;
  }
  std::size_t last = value.size();
  while (last > first &&
         std::isspace(static_cast<unsigned char>(value[last - 1]))) {
    --last;
  }
  return value.substr(first, last - first);
}

bool is_upper_alnum(char c) {
  const unsigned char uc = static_cast<unsigned char>(c);
  return std::isdigit(uc) || std::isupper(uc);
}

bool valid_exact_title_id(const std::string &value) {
  if (value.size() != 9) {
    return false;
  }
  for (char c : value) {
    if (!is_upper_alnum(c)) {
      return false;
    }
  }
  return true;
}

bool valid_title_id_prefix(const std::string &value) {
  if (value.empty() || value.size() >= 9) {
    return false;
  }
  for (char c : value) {
    if (!is_upper_alnum(c)) {
      return false;
    }
  }
  return true;
}

template <std::size_t N>
bool parse_allowlist_csv(const char *raw,
                         bool (*validator)(const std::string &),
                         std::array<std::string, N> *values,
                         std::size_t *count) {
  const std::string input = trim_copy(raw);
  std::array<std::string, N> parsed{};
  std::size_t parsed_count = 0;

  if (equals_ignore_case(input.c_str(), "none")) {
    *values = parsed;
    *count = 0;
    return true;
  }
  if (input.empty()) {
    return false;
  }

  std::size_t start = 0;
  while (start <= input.size()) {
    const std::size_t comma = input.find(',', start);
    const std::string token = trim_copy(input.substr(
        start, comma == std::string::npos ? std::string::npos : comma - start));
    if (!validator(token)) {
      return false;
    }

    bool duplicate = false;
    for (std::size_t i = 0; i < parsed_count; ++i) {
      if (parsed[i] == token) {
        duplicate = true;
        break;
      }
    }
    if (!duplicate) {
      if (parsed_count >= N) {
        return false;
      }
      parsed[parsed_count++] = token;
    }

    if (comma == std::string::npos) {
      break;
    }
    start = comma + 1;
  }

  *values = parsed;
  *count = parsed_count;
  return true;
}

template <std::size_t N>
std::string serialize_allowlist_csv(const std::array<std::string, N> &values,
                                    std::size_t count) {
  if (count == 0) {
    return "none";
  }
  if (count > N) {
    count = N;
  }

  std::string out;
  for (std::size_t i = 0; i < count; ++i) {
    if (i != 0) {
      out += ',';
    }
    out += values[i];
  }
  return out;
}

bool parse_fan_control(const char *s, bool def) {
  if (equals_ignore_case(s, "automatic")) {
    return false;
  }
  if (equals_ignore_case(s, "temperature_threshold")) {
    return true;
  }
  return def;
}

const char *fan_control_name(bool enabled) {
  return enabled ? "temperature_threshold" : "automatic";
}

int parse_overlay_edge(const char *s, int def) {
  if (equals_ignore_case(s, "top")) {
    return 0;
  }
  if (equals_ignore_case(s, "bottom")) {
    return 2;
  }
  return def;
}

const char *overlay_edge_name(int pos) {
  return pos == 2 || pos == 3 ? "bottom" : "top";
}

int parse_overlay_align(const char *s, int def) {
  if (equals_ignore_case(s, "left")) {
    return kOverlayAlignLeft;
  }
  if (equals_ignore_case(s, "center")) {
    return kOverlayAlignCenter;
  }
  if (equals_ignore_case(s, "right")) {
    return kOverlayAlignRight;
  }
  return def;
}

const char *overlay_align_name(int align) {
  if (align == kOverlayAlignLeft) {
    return "left";
  }
  if (align == kOverlayAlignRight) {
    return "right";
  }
  return "center";
}

bool parse_cpu_usage_mode(const char *s, bool def) {
  if (equals_ignore_case(s, "average")) {
    return false;
  }
  if (equals_ignore_case(s, "per_core")) {
    return true;
  }
  return def;
}

const char *cpu_usage_mode_name(bool per_core) {
  return per_core ? "per_core" : "average";
}

int parse_overlay_font_size(const char *s, int def) {
  if (equals_ignore_case(s, "small")) {
    return kOverlayFontSmall;
  }
  if (equals_ignore_case(s, "medium")) {
    return kOverlayFontMedium;
  }
  if (equals_ignore_case(s, "large")) {
    return kOverlayFontLarge;
  }
  return def;
}

int parse_overlay_metric_token(const char *s) {
  if (equals_ignore_case(s, "fps")) {
    return kOverlayMetricFps;
  }
  if (equals_ignore_case(s, "cpu")) {
    return kOverlayMetricCpu;
  }
  if (equals_ignore_case(s, "gpu")) {
    return kOverlayMetricGpu;
  }
  if (equals_ignore_case(s, "memory") || equals_ignore_case(s, "ram")) {
    return kOverlayMetricMemory;
  }
  if (equals_ignore_case(s, "ip")) {
    return kOverlayMetricIp;
  }
  if (equals_ignore_case(s, "fan")) {
    return kOverlayMetricFan;
  }
  return -1;
}

void parse_overlay_order(const char *s,
                         std::array<int, kOverlayMetricCount> *out) {
  std::array<int, kOverlayMetricCount> parsed;
  parsed.fill(-1);
  bool seen[kOverlayMetricCount] = {};
  int count = 0;
  const std::string input(s);
  std::size_t start = 0;
  while (start <= input.size()) {
    const std::size_t comma = input.find(',', start);
    const std::string token = trim_copy(input.substr(
        start, comma == std::string::npos ? std::string::npos : comma - start));
    const int metric = parse_overlay_metric_token(token.c_str());
    if (metric >= 0 && !seen[metric]) {
      seen[metric] = true;
      parsed[count++] = metric;
    }
    if (comma == std::string::npos) {
      break;
    }
    start = comma + 1;
  }
  overlay_normalize_order(parsed);
  *out = parsed;
}

std::string
serialize_overlay_order(const std::array<int, kOverlayMetricCount> &order) {
  auto normalized = order;
  overlay_normalize_order(normalized);
  std::string out;
  for (int i = 0; i < kOverlayMetricCount; ++i) {
    if (i != 0) {
      out += ',';
    }
    out += overlay_metric_name(normalized[i]);
  }
  return out;
}

int parse_cheats_shortcut(const char *s, int def) {
  if (equals_ignore_case(s, "off")) {
    return 0;
  }
  if (equals_ignore_case(s, "r3_l3")) {
    return 1;
  }
  if (equals_ignore_case(s, "l2_triangle")) {
    return 2;
  }
  if (equals_ignore_case(s, "long_options")) {
    return 3;
  }
  if (equals_ignore_case(s, "long_share")) {
    return 4;
  }
  if (equals_ignore_case(s, "share")) {
    return 5;
  }
  return def;
}

const char *cheats_shortcut_name(int shortcut) {
  switch (shortcut) {
  case 1:
    return "r3_l3";
  case 2:
    return "l2_triangle";
  case 3:
    return "long_options";
  case 4:
    return "long_share";
  case 5:
    return "share";
  case 0:
  default:
    return "off";
  }
}

int parse_toolbox_shortcut(const char *s, int def) {
  if (equals_ignore_case(s, "off")) {
    return 0;
  }
  if (equals_ignore_case(s, "l2_r3")) {
    return 1;
  }
  if (equals_ignore_case(s, "long_share")) {
    return 2;
  }
  if (equals_ignore_case(s, "share")) {
    return 3;
  }
  return def;
}

const char *toolbox_shortcut_name(int shortcut) {
  switch (shortcut) {
  case 1:
    return "l2_r3";
  case 2:
    return "long_share";
  case 3:
    return "share";
  case 0:
  default:
    return "off";
  }
}

std::string bool_text(bool value) { return value ? "true" : "false"; }

#include "settings_aniketos.inc"

bool apply_parser(IniParser *parser, Settings *out) {
  int version = 0;
  if (!parse_int_value(ini_get(parser, "meta.schema_version"), &version) ||
      version != kSettingsSchemaVersion) {
    return false;
  }

  out->schema_version = version;
  out->ui_lang =
      parse_language(ini_get(parser, "toolbox.language"), out->ui_lang);
  out->startup_open_after_load = parse_startup_open_after_load(
      ini_get(parser, "startup.open_after_load"),
      out->startup_open_after_load);
  out->display_tids = parse_bool(
      ini_get(parser, "home_screen.show_title_ids"), out->display_tids);
  out->aniketoshen_game_opts =
      parse_bool(ini_get(parser, "game_menu.show_onionhen_options"),
                 out->aniketoshen_game_opts);
  out->aniketoshen_game_opts =
      parse_bool(ini_get(parser, "game_menu.show_aniketoshen_options"),
                 out->aniketoshen_game_opts);
  out->rest_mode_delay_seconds = static_cast<uint64_t>(parse_int_range(
      ini_get(parser, "rest_mode.resume_reinject_delay_seconds"),
      static_cast<int>(out->rest_mode_delay_seconds), kRestModeDelayMinSeconds,
      kRestModeDelayMaxSeconds));
  out->cheats_mirror = parse_cheats_mirror(ini_get(parser, "cheats.mirror"),
                                           out->cheats_mirror);
  apply_aniketos_keys(parser, out);
  out->app_jailbreak_enabled =
      parse_bool(ini_get(parser, "app_jailbreak.enabled"),
                 out->app_jailbreak_enabled);
  out->debug_app_jb_msg =
      parse_bool(ini_get(parser, "app_jailbreak.debug_notifications"),
                 out->debug_app_jb_msg);
  out->pluginloader_notify =
      parse_bool(ini_get(parser, "pluginloader.notifications"),
                 out->pluginloader_notify);
  if (const char *exact = ini_get(parser, "app_jailbreak.exact_title_ids")) {
    (void)parse_allowlist_csv(
        exact, valid_exact_title_id,
        &out->app_jailbreak_allowlist.exact_title_ids,
        &out->app_jailbreak_allowlist.exact_title_id_count);
  }
  if (const char *prefixes =
          ini_get(parser, "app_jailbreak.title_id_prefixes")) {
    (void)parse_allowlist_csv(
        prefixes, valid_title_id_prefix,
        &out->app_jailbreak_allowlist.title_id_prefixes,
        &out->app_jailbreak_allowlist.title_id_prefix_count);
  }
  out->enable_fan_speed =
      parse_fan_control(ini_get(parser, "cooling.fan_control"),
                        out->enable_fan_speed);
  out->fan_threshold =
      parse_int_range(ini_get(parser, "cooling.temperature_threshold_celsius"),
                      out->fan_threshold, kFanThresholdMinCelsius,
                      kFanThresholdMaxCelsius);
  out->overlay_enabled =
      parse_bool(ini_get(parser, "overlay.enabled"), out->overlay_enabled);
  out->overlay_background = parse_bool(
      ini_get(parser, "overlay.background"), out->overlay_background);
  out->overlay_pos =
      parse_overlay_edge(ini_get(parser, "overlay.edge"), out->overlay_pos);
  out->overlay_align =
      parse_overlay_align(ini_get(parser, "overlay.align"), out->overlay_align);
  out->overlay_cpu =
      parse_bool(ini_get(parser, "overlay.show_cpu"), out->overlay_cpu);
  out->all_cpu_usage =
      parse_cpu_usage_mode(ini_get(parser, "overlay.cpu_usage_mode"),
                           out->all_cpu_usage);
  out->overlay_gpu =
      parse_bool(ini_get(parser, "overlay.show_gpu"), out->overlay_gpu);
  out->overlay_fps =
      parse_bool(ini_get(parser, "overlay.show_fps"), out->overlay_fps);
  out->overlay_ram =
      parse_bool(ini_get(parser, "overlay.show_memory"), out->overlay_ram);
  out->overlay_ip = parse_bool(ini_get(parser, "overlay.show_ip_address"),
                               out->overlay_ip);
  out->overlay_fan = parse_bool(ini_get(parser, "overlay.show_fan_duty"),
                                out->overlay_fan);
  out->overlay_font_size = parse_overlay_font_size(
      ini_get(parser, "overlay.font_size"), out->overlay_font_size);
  if (const char *order = ini_get(parser, "overlay.order")) {
    parse_overlay_order(order, &out->overlay_order);
  }
  out->cheats_shortcut_opt =
      parse_cheats_shortcut(ini_get(parser, "shortcuts.cheats_menu"),
                            out->cheats_shortcut_opt);
  out->toolbox_shortcut_opt =
      parse_toolbox_shortcut(ini_get(parser, "shortcuts.toolbox"),
                             out->toolbox_shortcut_opt);
  const char *payload_autostart =
      ini_get(parser, "payload_center.autostart_enabled");
  out->payload_autostart_enabled =
      parse_bool(payload_autostart, out->payload_autostart_enabled);
  const bool default_kstuff_autoload =
      payload_autostart == nullptr || out->kstuff_autoload;
  out->kstuff_autoload = parse_bool(ini_get(parser, "kstuff.autoload"),
                                    default_kstuff_autoload);
  out->update_auto_check =
      ini_get(parser, "update.channel")
          ? true
          : parse_bool(ini_get(parser, "update.auto_check"),
                       out->update_auto_check);
  apply_shell_menu_section(parser, out);
  return true;
}

bool write_file_contents(const char *path, const std::string &body) {
  if (!path || path[0] == '\0') {
    return false;
  }
  char temp_path[1024];
  const unsigned sequence =
      g_temp_sequence.fetch_add(1, std::memory_order_relaxed);
  const int length = std::snprintf(
      temp_path, sizeof(temp_path), "%s.tmp.%d.%u", path,
      static_cast<int>(getpid()), sequence);
  if (length < 0 || static_cast<size_t>(length) >= sizeof(temp_path)) {
    return false;
  }
  unlink(temp_path);
  const int fd = open(temp_path, O_WRONLY | O_CREAT | O_EXCL, 0666);
  if (fd < 0) {
    return false;
  }
  std::size_t written = 0;
  bool ok = true;
  while (written < body.size()) {
    const ssize_t count =
        write(fd, body.data() + written, body.size() - written);
    if (count < 0 && errno == EINTR) {
      continue;
    }
    if (count <= 0) {
      ok = false;
      break;
    }
    written += static_cast<std::size_t>(count);
  }
  if (ok && fsync(fd) != 0) {
    ok = false;
  }
  if (close(fd) != 0) {
    ok = false;
  }
  if (ok && rename(temp_path, path) != 0) {
    ok = false;
  }
  if (!ok) {
    unlink(temp_path);
  }
  return ok;
}

bool try_load_file(const char *path, Settings *out) {
  if (!is_regular_file(path)) {
    return false;
  }
  std::unique_ptr<IniParser> parser(new (std::nothrow) IniParser{});
  if (!parser || !ini_parser_load(parser.get(), path)) {
    return false;
  }
  Settings next = *out;
  if (!apply_parser(parser.get(), &next)) {
    return false;
  }
  *out = next;
  g_last_loaded_path = path;
  return true;
}

time_t file_mtime(const char *path) {
  if (!path) {
    return 0;
  }
  struct stat st {};
  if (stat(path, &st) != 0 || !S_ISREG(st.st_mode)) {
    return 0;
  }
  return st.st_mtime;
}

}

std::string settings_serialize(const Settings &in) {
  std::string out;
  out.reserve(4096);
  out += "# " ANIKETOS_DIST_NAME " configuration\n";
  out += "#\n";
  out += "# This file uses semantic schema version 1.\n";
  out += "# Boolean fields accept true or false.\n";
  out += "# Keep key names lowercase and do not add inline comments after values.\n";
  out += "\n";
  out += "[meta]\n";
  out += "# schema_version identifies this config format.\n";
  out += "# Available values: 1\n";
  out += "schema_version=" + std::to_string(kSettingsSchemaVersion) + "\n";
  out += "\n";
  out += "[toolbox]\n";
  out += "# language controls the Toolbox UI and notification language.\n";
  out += "# Available values: system, zh-Hans, zh-Hant, en, ja, ko, fr, de, it, es, pt-BR, pl, ru, ar, th\n";
  out += "# system follows the PS5 system language when it can be detected.\n";
  out += "language=" + std::string(language_name(in.ui_lang)) + "\n";
  out += "\n";
  out += "[startup]\n";
  out += "# open_after_load chooses which page opens after " ANIKETOS_DIST_NAME " finishes loading.\n";
  out += "# Available values: none, home_menu\n";
  out += "open_after_load=" +
       std::string(startup_open_after_load_name(in.startup_open_after_load)) +
       "\n";
  out += "\n";
  append_account_section(out, in);
  append_reports_section(out, in);
  out += "[home_screen]\n";
  out += "# show_title_ids displays app Title IDs on the PS5 home screen.\n";
  out += "# Available values: true, false\n";
  out += "show_title_ids=" + bool_text(in.display_tids) + "\n";
  out += "\n";
  out += "[game_menu]\n";
  out += "# show_aniketoshen_options adds " ANIKETOS_DIST_NAME " entries to the game options menu.\n";
  out += "# Available values: true, false\n";
  out += std::string(kGameMenuOptionsKey) + "=" +
       bool_text(in.aniketoshen_game_opts) + "\n";
  out += "\n";
  out += "[rest_mode]\n";
  out += "# resume_reinject_delay_seconds waits after trophy SPRX are ready,\n";
  out += "# then re-injects the Toolbox on Rest Mode resume.\n";
  out += "# Available values: 0 through 255 seconds.\n";
  out += "resume_reinject_delay_seconds=" +
       std::to_string(static_cast<unsigned long long>(in.rest_mode_delay_seconds)) +
       "\n";
  out += "\n";
  out += "[cheats]\n";
  out += "# mirror selects the git host for online cheat catalogs.\n";
  out += "# Available values: auto, github, cnb\n";
  out += "# auto uses cnb.cool when the UI/system language is zh-Hans, otherwise GitHub.\n";
  out += "mirror=" + std::string(cheats_mirror_name(in.cheats_mirror)) + "\n";
  append_cheats_visual_keys(out, in);
  out += "\n";
  out += "[app_jailbreak]\n";
  out += "# enabled controls the App lifecycle and sandbox event listeners. "
       "When false,\n";
  out += "# " ANIKETOS_DIST_NAME " does not register either listener.\n";
  out += "# Available values: true, false\n";
  out += "enabled=" + bool_text(in.app_jailbreak_enabled) + "\n";
  out += "# debug_notifications shows a notification when " ANIKETOS_DIST_NAME " jailbreaks an app.\n";
  out += "# Available values: true, false\n";
  out += "debug_notifications=" + bool_text(in.debug_app_jb_msg) + "\n";
  out += "# exact_title_ids is a comma-separated list of exact 9-character Title IDs.\n";
  out += "# Use none to disable all exact Title IDs; maximum 20 entries.\n";
  out += "exact_title_ids=" +
       serialize_allowlist_csv(
           in.app_jailbreak_allowlist.exact_title_ids,
           in.app_jailbreak_allowlist.exact_title_id_count) +
       "\n";
  out += "# title_id_prefixes is a comma-separated list of uppercase prefixes.\n";
  out += "# Use none to disable prefix matching; bare wildcards are not accepted.\n";
  out += "title_id_prefixes=" +
       serialize_allowlist_csv(
           in.app_jailbreak_allowlist.title_id_prefixes,
           in.app_jailbreak_allowlist.title_id_prefix_count) +
       "\n";
  out += "\n";
  out += "[pluginloader]\n";
  out += "# notifications names the plugins a game's plugin folder loaded, with their type.\n";
  out += "# Available values: true, false\n";
  out += "notifications=" + bool_text(in.pluginloader_notify) + "\n";
  out += "\n";
  out += "[cooling]\n";
  out += "# fan_control chooses between stock fan behavior and a manual threshold.\n";
  out += "# Available values: automatic, temperature_threshold\n";
  out += "fan_control=" + std::string(fan_control_name(in.enable_fan_speed)) + "\n";
  out += "# temperature_threshold_celsius is used when fan_control is temperature_threshold.\n";
  out += "# Available values: 0 through 100\n";
  out += "temperature_threshold_celsius=" + std::to_string(in.fan_threshold) + "\n";
  out += "\n";
  out += "[overlay]\n";
  out += "# enabled shows or hides the complete game monitor bar.\n";
  out += "# Available values: true, false\n";
  out += "enabled=" + bool_text(in.overlay_enabled) + "\n";
  out += "# background controls the translucent panel behind the monitor bar.\n";
  out += "# Available values: true, false\n";
  out += "background=" + bool_text(in.overlay_background) + "\n";
  out += "# edge chooses the screen edge used by the monitor bar.\n";
  out += "# Available values: top, bottom\n";
  out += "edge=" + std::string(overlay_edge_name(in.overlay_pos)) + "\n";
  out += "# align packs metrics to the left, center, or right of the bar.\n";
  out += "# Available values: left, center, right\n";
  out += "align=" + std::string(overlay_align_name(in.overlay_align)) + "\n";
  out += "# show_cpu displays CPU temperature and usage.\n";
  out += "# Available values: true, false\n";
  out += "show_cpu=" + bool_text(in.overlay_cpu) + "\n";
  out += "# cpu_usage_mode controls whether CPU usage is averaged or per core.\n";
  out += "# Available values: average, per_core\n";
  out += "cpu_usage_mode=" + std::string(cpu_usage_mode_name(in.all_cpu_usage)) +
       "\n";
  out += "# show_gpu displays GPU temperature and usage.\n";
  out += "# Available values: true, false\n";
  out += "show_gpu=" + bool_text(in.overlay_gpu) + "\n";
  out += "# show_fps displays the skip-hook in-game frame rate.\n";
  out += "# Available values: true, false\n";
  out += "show_fps=" + bool_text(in.overlay_fps) + "\n";
  out += "# show_memory displays memory usage.\n";
  out += "# Available values: true, false\n";
  out += "show_memory=" + bool_text(in.overlay_ram) + "\n";
  out += "# show_ip_address displays the console LAN IP address.\n";
  out += "# Available values: true, false\n";
  out += "show_ip_address=" + bool_text(in.overlay_ip) + "\n";
  out += "# show_fan_duty displays the current fan duty in percent.\n";
  out += "# Available values: true, false\n";
  out += "show_fan_duty=" + bool_text(in.overlay_fan) + "\n";
  out += "# font_size sets the monitor bar text size.\n";
  out += "# Available values: small, medium, large\n";
  out += "font_size=" + std::string(overlay_font_size_name(in.overlay_font_size)) +
       "\n";
  out += "# order is the left-to-right metric sequence on the bar.\n";
  out += "# Available values: comma-separated fps, cpu, gpu, memory, ip, fan\n";
  out += "order=" + serialize_overlay_order(in.overlay_order) + "\n";
  out += "\n";
  out += "[shortcuts]\n";
  out += "# cheats_menu controls the shortcut that opens the cheats menu.\n";
  out += "# Available values: off, r3_l3, l2_triangle, long_options, long_share, share\n";
  out += "cheats_menu=" + std::string(cheats_shortcut_name(in.cheats_shortcut_opt)) +
       "\n";
  out += "# toolbox controls the shortcut that opens the " ANIKETOS_DIST_NAME " Toolbox.\n";
  out += "# Available values: off, l2_r3, long_share, share\n";
  out += "toolbox=" + std::string(toolbox_shortcut_name(in.toolbox_shortcut_opt)) +
       "\n";
  out += "\n";
  out += "[payload_center]\n";
  out += "# autostart_enabled starts payloads with a .auto_start marker on boot.\n";
  out += "# Available values: true, false\n";
  out += "autostart_enabled=" + bool_text(in.payload_autostart_enabled) + "\n";
  out += "\n";
  out += "[update]\n";
  out += "# auto_check checks GitHub for a newer " ANIKETOS_DIST_NAME " build at boot.\n";
  out += "# Downloads are always started manually from the Toolbox.\n";
  out += "# Available values: true, false\n";
  out += "auto_check=" + bool_text(in.update_auto_check) + "\n";
  out += "\n";
  out += "[kstuff]\n";
  out += "# autoload loads kstuff when " ANIKETOS_DIST_NAME " starts.\n";
  out += "# Available values: true, false\n";
  out += "autoload=" + bool_text(in.kstuff_autoload) + "\n";
  append_services_sections(out, in);
  append_shell_menu_section(out, in);
  return out;
}

bool settings_load_file(const char *path, Settings *out) {
  if (!out || !path) {
    return false;
  }
  *out = Settings{};
  g_last_loaded_path.clear();
  return try_load_file(path, out);
}

bool settings_save_file(const char *path, const Settings &in) {
  if (!path) {
    return false;
  }
  return write_file_contents(path, settings_serialize(in));
}

bool settings_load_from(const SettingsPaths &paths, Settings *out) {
  if (!out) {
    return false;
  }
  *out = Settings{};
  g_last_loaded_path.clear();
  if (try_load_file(paths.primary, out)) {
    return true;
  }
  if (try_load_file(paths.shellui, out)) {
    return true;
  }
  if (is_regular_file(paths.primary) || is_regular_file(paths.shellui)) {
    return false;
  }
  if (try_load_file(paths.legacy_primary, out)) {
    return true;
  }
  if (try_load_file(paths.legacy_shellui, out)) {
    return true;
  }
  return false;
}

bool settings_load(Settings *out) {
  return settings_load_from(SettingsPaths{}, out);
}

bool settings_save(const Settings &in) {
  std::lock_guard<std::mutex> lock(g_save_mutex);
  const std::string body = settings_serialize(in);
  const bool primary_written = write_file_contents(kConfigPathPrimary, body);
  const bool shellui_written = write_file_contents(kConfigPathShellui, body);
  return primary_written || shellui_written;
}

bool settings_ensure_default() {
  if (is_regular_file(kConfigPathPrimary) ||
      is_regular_file(kConfigPathShellui)) {
    return true;
  }
  Settings loaded{};
  (void)settings_load(&loaded);
  return settings_save(loaded);
}

const char *settings_last_loaded_path() { return g_last_loaded_path.c_str(); }

time_t settings_config_newest_mtime() {
  const time_t primary_mtime = file_mtime(kConfigPathPrimary);
  const time_t shellui_mtime = file_mtime(kConfigPathShellui);
  return primary_mtime > shellui_mtime ? primary_mtime : shellui_mtime;
}

bool settings_config_is_newer_than(time_t since) {
  const time_t newest = settings_config_newest_mtime();
  if (newest == 0) {
    return false;
  }
  return newest > since;
}

}
