/* Copyright (C) 2025 OnionHEN / LightningMods */
#include <aniketos/distribution.h>
#include "onpress.hpp"
#include "toolbox_i18n.hpp"
#include "x5guard/diag.hpp"
#include "x5guard/dumper.hpp"
#include "aniketos_shell/rn_scripts/rn_reload.hpp"
#include <cerrno>
#include <climits>
#include <cstdint>
#include <cstdlib>

#ifndef ANIKETOS_REPORT_URL
#define ANIKETOS_REPORT_URL ""
#endif

namespace {

bool parse_int(const std::string &text, int *out) {
  char *end = nullptr;
  errno = 0;
  const long value = std::strtol(text.c_str(), &end, 10);
  if (end == text.c_str() || *end != '\0' || errno == ERANGE ||
      value < INT_MIN || value > INT_MAX) {
    return false;
  }
  *out = static_cast<int>(value);
  return true;
}

bool parse_toggle(const std::string &text, bool *out) {
  if (text == "1" || text == "true") {
    *out = true;
    return true;
  }
  if (text == "0" || text == "false") {
    *out = false;
    return true;
  }
  return false;
}

OnPressResult handle_start_opt(OnPressContext &ctx) {
  int destination = 0;
  if (!parse_int(ctx.value, &destination) ||
      (destination != aniketos::kStartupOpenNone &&
       destination != aniketos::kStartupOpenHomeMenu)) {
    return OnPressResult::EarlyReturn;
  }
  if (destination == g_settings.startup_open_after_load)
    return OnPressResult::EarlyReturn;
  g_settings.startup_open_after_load = destination;
  return OnPressResult::Handled;
}

OnPressResult handle_debug_jb(OnPressContext &ctx) {
  bool enabled = false;
  if (!parse_toggle(ctx.value, &enabled))
    return OnPressResult::EarlyReturn;
  if (enabled == g_settings.debug_app_jb_msg)
    return OnPressResult::EarlyReturn;
  g_settings.debug_app_jb_msg = enabled;
  ctx.reload_main = true;
  return OnPressResult::Handled;
}

OnPressResult handle_debug_plugins(OnPressContext &ctx) {
  bool enabled = false;
  if (!parse_toggle(ctx.value, &enabled))
    return OnPressResult::EarlyReturn;
  if (enabled == g_settings.pluginloader_notify)
    return OnPressResult::EarlyReturn;
  g_settings.pluginloader_notify = enabled;
  ctx.reload_main = true;
  return OnPressResult::Handled;
}

OnPressResult handle_x5guard_psn_blocker(OnPressContext &ctx) {
  bool enabled = false;
  if (!parse_toggle(ctx.value, &enabled))
    return OnPressResult::EarlyReturn;
  if (enabled == g_settings.x5guard_psn_blocker)
    return OnPressResult::EarlyReturn;
  g_settings.x5guard_psn_blocker = enabled;
  return OnPressResult::Handled;
}

OnPressResult handle_x5guard_diag_auto(OnPressContext &ctx) {
  bool enabled = false;
  if (!parse_toggle(ctx.value, &enabled))
    return OnPressResult::EarlyReturn;
  if (enabled == g_settings.x5guard_diag_send)
    return OnPressResult::EarlyReturn;
  g_settings.x5guard_diag_send = enabled;
  return OnPressResult::Handled;
}

OnPressResult handle_x5guard_alerts(OnPressContext &ctx) {
  bool enabled = false;
  if (!parse_toggle(ctx.value, &enabled))
    return OnPressResult::EarlyReturn;
  if (enabled == g_settings.x5guard_alerts)
    return OnPressResult::EarlyReturn;
  g_settings.x5guard_alerts = enabled;
  return OnPressResult::Handled;
}

OnPressResult handle_x5guard_dns(OnPressContext &ctx) {
  bool enabled = false;
  if (!parse_toggle(ctx.value, &enabled))
    return OnPressResult::EarlyReturn;
  if (enabled == g_settings.x5guard_dns)
    return OnPressResult::EarlyReturn;
  g_settings.x5guard_dns = enabled;
  ctx.reload_util = true;
  return OnPressResult::Handled;
}

OnPressResult handle_x5guard_dump(OnPressContext &ctx) {
  bool enabled = false;
  if (!parse_toggle(ctx.value, &enabled))
    return OnPressResult::EarlyReturn;
  if (enabled == g_settings.x5guard_dumper)
    return OnPressResult::EarlyReturn;
  g_settings.x5guard_dumper = enabled;
  return OnPressResult::Handled;
}

OnPressResult handle_x5guard_dump_now(OnPressContext &ctx) {
  ctx.dirty = !g_settings.x5guard_dumper;
  g_settings.x5guard_dumper = true;
  shellui_request_presence_reload(0, true);
  shellui_request_overlay_reload(6000);
  notify("%s", toolbox_i18n::format("x5guard.dump.reloading_fmt",
                                    X5Guard::Dumper::Folder())
                  .c_str());
  return OnPressResult::Consumed;
}

OnPressResult handle_x5guard_dump_delete(OnPressContext &ctx) {
  ctx.dirty = false;
  unsigned long long bytes = 0;
  int files = 0;
  const char *key = "x5guard.dump.delete_failed";
  if (X5Guard::Dumper::FolderUsage(&bytes, &files) && files == 0)
    key = "x5guard.dump.delete_empty";
  else if (X5Guard::Dumper::DeleteAll())
    key = "x5guard.dump.deleted";
  notify("%s", toolbox_i18n::tr(key));
  return OnPressResult::Consumed;
}

OnPressResult handle_x5guard_dump_send(OnPressContext &ctx) {
  ctx.dirty = false;
  if (!ANIKETOS_REPORT_URL[0]) {
    notify("%s", toolbox_i18n::tr("x5guard.dump.send_unavailable"));
    return OnPressResult::Consumed;
  }
  unsigned long long bytes = 0;
  int files = 0;
  if (X5Guard::Dumper::FolderUsage(&bytes, &files) && files == 0) {
    notify("%s", toolbox_i18n::tr("x5guard.dump.send_none"));
    return OnPressResult::Consumed;
  }
  std::string state;
  const bool sent =
      IPC_Client::getInstance(true).IPCSendCommand(BREW_UTIL_SEND_DUMPS, state);
  const char *key = "x5guard.dump.send_failed";
  if (sent) {
    if (state == "queued")
      key = "x5guard.dump.sending";
    else if (state == "busy")
      key = "x5guard.dump.send_busy";
    else if (state == "off")
      key = "x5guard.dump.send_unavailable";
  }
  notify("%s", toolbox_i18n::tr(key));
  return OnPressResult::Consumed;
}

constexpr const char *kDiagReportPath =
    ANIKETOS_DIST_DATA_ROOT "/x5guard_diag.json";

OnPressResult handle_x5guard_diag_write(OnPressContext &ctx) {
  ctx.dirty = false;
  if (X5Guard::Diag::WriteReport().empty())
    notify("%s", toolbox_i18n::tr("x5guard.diag.write_failed"));
  else
    notify("%s", toolbox_i18n::format("x5guard.diag.written_fmt",
                                      kDiagReportPath)
                    .c_str());
  return OnPressResult::Consumed;
}

OnPressResult handle_x5guard_diag_send(OnPressContext &ctx) {
  ctx.dirty = false;
  if (!ANIKETOS_REPORT_URL[0]) {
    notify("%s", toolbox_i18n::format("x5guard.diag.no_relay_fmt",
                                      kDiagReportPath)
                    .c_str());
    return OnPressResult::Consumed;
  }
  if (!g_settings.x5guard_diag_send) {
    notify("%s", toolbox_i18n::tr("x5guard.diag.send_off"));
    return OnPressResult::Consumed;
  }
  (void)X5Guard::Diag::WriteReport();
  std::string state;
  if (!IPC_Client::getInstance(true).IPCSendCommand(BREW_UTIL_SEND_X5GUARD_DIAG,
                                                    state)) {
    notify("%s", toolbox_i18n::tr("x5guard.diag.send_failed"));
    return OnPressResult::Consumed;
  }
  const char *key = nullptr;
  if (state == "queued")
    key = "x5guard.diag.sending";
  else if (state == "busy")
    key = "x5guard.diag.busy";
  else if (state == "limit")
    key = "x5guard.diag.limit";
  notify("%s", toolbox_i18n::tr(key ? key : "x5guard.diag.send_off"));
  return OnPressResult::Consumed;
}

OnPressResult handle_app_jailbreak_enabled(OnPressContext &ctx) {
  bool enabled = false;
  if (!parse_toggle(ctx.value, &enabled))
    return OnPressResult::EarlyReturn;
  if (enabled == g_settings.app_jailbreak_enabled)
    return OnPressResult::EarlyReturn;
  g_settings.app_jailbreak_enabled = enabled;
  ctx.reload_main = true;
  return OnPressResult::Handled;
}

OnPressResult handle_custom_game_opts(OnPressContext &ctx) {
  bool enabled = false;
  if (!parse_toggle(ctx.value, &enabled))
    return OnPressResult::EarlyReturn;
  if (enabled == g_settings.aniketoshen_game_opts)
    return OnPressResult::EarlyReturn;
  g_settings.aniketoshen_game_opts = enabled;
  return OnPressResult::Handled;
}

OnPressResult handle_ui_lang(OnPressContext &ctx) {
  int lang = 0;
  if (!parse_int(ctx.value, &lang) || lang < aniketos::kUiLanguageSystem ||
      lang > aniketos::kUiLanguageTh)
    return OnPressResult::EarlyReturn;
  if (lang == g_settings.ui_lang)
    return OnPressResult::EarlyReturn;
  g_settings.ui_lang = lang;
  toolbox_i18n::apply_system_or_ui_lang(lang);
  ctx.reload_main = true;
  ctx.reload_util = true;
  notify("notify.lang.saved");
  return OnPressResult::Handled;
}

OnPressResult handle_rest_1(OnPressContext &ctx) {
  int selected = 0;
  if (!parse_int(ctx.value, &selected) ||
      selected < aniketos::kRestModeDelayMinSeconds ||
      selected > aniketos::kRestModeDelayMaxSeconds) {
    return OnPressResult::EarlyReturn;
  }
  const uint64_t delay = static_cast<uint64_t>(selected);
  if (delay == g_settings.rest_mode_delay_seconds)
    return OnPressResult::EarlyReturn;
  g_settings.rest_mode_delay_seconds = delay;
  ctx.reload_main = true;
  return OnPressResult::Handled;
}

OnPressResult handle_enable_fan_speed(OnPressContext &ctx) {
  bool enabled = false;
  if (!parse_toggle(ctx.value, &enabled))
    return OnPressResult::EarlyReturn;
  if (enabled == g_settings.enable_fan_speed)
    return OnPressResult::EarlyReturn;
  g_settings.enable_fan_speed = enabled;
  IPC_Client::getInstance(false).Set_Fan_Threshold(g_settings.fan_threshold,
                                                   g_settings.enable_fan_speed);
  return OnPressResult::Handled;
}

OnPressResult handle_fan_speed(OnPressContext &ctx) {
  int threshold = 0;
  if (!parse_int(ctx.value, &threshold))
    return OnPressResult::EarlyReturn;
  threshold = aniketos::clamp_fan_threshold(threshold);
  if (!g_settings.enable_fan_speed) {
    notify("notify.fan.not_enabled");
    return OnPressResult::EarlyReturn;
  }
  if (threshold == g_settings.fan_threshold)
    return OnPressResult::EarlyReturn;
  g_settings.fan_threshold = threshold;
  IPC_Client::getInstance(false).Set_Fan_Threshold(g_settings.fan_threshold,
                                                   g_settings.enable_fan_speed);
  return OnPressResult::Handled;
}

OnPressResult handle_cheats_mirror(OnPressContext &ctx) {
  int mirror = 0;
  if (!parse_int(ctx.value, &mirror) ||
      (mirror != aniketos::kCheatsMirrorAuto &&
       mirror != aniketos::kCheatsMirrorGithub &&
       mirror != aniketos::kCheatsMirrorCnb)) {
    return OnPressResult::EarlyReturn;
  }
  if (mirror == g_settings.cheats_mirror)
    return OnPressResult::EarlyReturn;
  g_settings.cheats_mirror = mirror;
  ctx.reload_util = true;
  return OnPressResult::Handled;
}

OnPressResult handle_cheats_shortcut(OnPressContext &ctx) {
  int value = 0;
  if (!parse_int(ctx.value, &value) || value < CHEATS_SC_OFF ||
      value > CHEATS_SINGLE_SHARE) {
    return OnPressResult::EarlyReturn;
  }
  if (value == g_settings.cheats_shortcut_opt)
    return OnPressResult::EarlyReturn;
  const Cheats_Shortcut opt = static_cast<Cheats_Shortcut>(value);
  if (opt == CHEATS_SINGLE_SHARE &&
      g_settings.toolbox_shortcut_opt == TOOLBOX_SINGLE_SHARE) {
    notify("notify.shortcut.toolbox_cheats");
    return OnPressResult::EarlyReturn;
  }
  if (opt == CHEATS_LONG_SHARE &&
      g_settings.toolbox_shortcut_opt == TOOLBOX_LONG_SHARE) {
    notify("notify.shortcut.toolbox_cheats_long");
    return OnPressResult::EarlyReturn;
  }
  g_settings.cheats_shortcut_opt = value;
  return OnPressResult::Handled;
}

OnPressResult handle_toolbox_shortcut(OnPressContext &ctx) {
  int value = 0;
  if (!parse_int(ctx.value, &value) || value < TOOLBOX_SC_OFF ||
      value > TOOLBOX_SINGLE_SHARE) {
    return OnPressResult::EarlyReturn;
  }
  if (value == g_settings.toolbox_shortcut_opt)
    return OnPressResult::EarlyReturn;
  const Toolbox_Shortcut opt = static_cast<Toolbox_Shortcut>(value);
  if (opt == TOOLBOX_SINGLE_SHARE &&
      g_settings.cheats_shortcut_opt == CHEATS_SINGLE_SHARE) {
    notify("notify.shortcut.cheats_toolbox");
    return OnPressResult::EarlyReturn;
  }
  if (opt == TOOLBOX_LONG_SHARE &&
      g_settings.cheats_shortcut_opt == CHEATS_LONG_SHARE) {
    notify("notify.shortcut.cheats_toolbox_long");
    return OnPressResult::EarlyReturn;
  }
  g_settings.toolbox_shortcut_opt = value;
  return OnPressResult::Handled;
}

const OnPressExactEntry kExact[] = {
    {"id_start_opt", handle_start_opt},
    {"id_app_jailbreak_enabled", handle_app_jailbreak_enabled},
    {"id_debug_jb", handle_debug_jb},
    {"id_debug_plugins", handle_debug_plugins},
    {"id_x5guard_psn_blocker", handle_x5guard_psn_blocker},
    {"id_x5guard_alerts", handle_x5guard_alerts},
    {"id_x5guard_dns", handle_x5guard_dns},
    {"id_x5guard_diag_auto", handle_x5guard_diag_auto},
    {"id_x5guard_diag_write", handle_x5guard_diag_write},
    {"id_x5guard_diag_send", handle_x5guard_diag_send},
    {"id_x5guard_dump", handle_x5guard_dump},
    {"id_x5guard_dump_now", handle_x5guard_dump_now},
    {"id_x5guard_dump_delete", handle_x5guard_dump_delete},
    {"id_x5guard_dump_send", handle_x5guard_dump_send},
    {"id_custom_game_opts", handle_custom_game_opts},
    {"id_ui_lang", handle_ui_lang},
    {"id_rest_1", handle_rest_1},
    {"id_enable_fan_speed", handle_enable_fan_speed},
    {"id_fan_speed", handle_fan_speed},
    {"id_cheats_mirror", handle_cheats_mirror},
    {"id_cheats_shortcut", handle_cheats_shortcut},
    {"id_toolbox_shortcut", handle_toolbox_shortcut},
};

}

const OnPressExactEntry *onpress_system_exact(size_t *count) {
  *count = sizeof(kExact) / sizeof(kExact[0]);
  return kExact;
}
