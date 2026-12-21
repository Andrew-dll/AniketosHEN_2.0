/* Copyright (C) 2025 OnionHEN / LightningMods */

#include "toolbox_values.hpp"

#include "aniketos_shell/toolbox/kbm_toolbox.hpp"
#include "dynamic_ui_runtime.hpp"
#include "external_sprx_ui.hpp"
#include "payload_center.hpp"
#include "plugin_sprx_pages.hpp"
#include "shellui_payload_state.hpp"
#include "shellui_state.hpp"

#include <aniketos/payload_config.h>

#include <algorithm>
#include <iterator>
#include <string>
#include <string_view>

namespace {

std::string bool_str(bool value) { return value ? "1" : "0"; }

std::string int_str(int value) { return std::to_string(value); }

struct ExactValueEntry {
  const char *id;
  std::string (*read)();
};

const ExactValueEntry kExactValues[] = {
    {"id_start_opt", []() -> std::string {
       return int_str(g_settings.startup_open_after_load);
     }},
    {"id_overlay_enabled",
     []() -> std::string { return bool_str(g_settings.overlay_enabled); }},
    {"id_overlay_background",
     []() -> std::string { return bool_str(g_settings.overlay_background); }},
    {"id_overlay_gpu",
     []() -> std::string { return bool_str(g_settings.overlay_gpu); }},
    {"id_overlay_fps",
     []() -> std::string { return bool_str(g_settings.overlay_fps); }},
    {"id_overlay_ip",
     []() -> std::string { return bool_str(g_settings.overlay_ip); }},
    {"id_overlay_fan",
     []() -> std::string { return bool_str(g_settings.overlay_fan); }},
    {"id_all_cpu_usage",
     []() -> std::string { return bool_str(g_settings.all_cpu_usage); }},
    {"id_overlay_cpu",
     []() -> std::string { return bool_str(g_settings.overlay_cpu); }},
    {"id_overlay_ram",
     []() -> std::string { return bool_str(g_settings.overlay_ram); }},
    {"id_plugin_kstuff_autoload",
     []() -> std::string { return bool_str(g_settings.kstuff_autoload); }},
    {"id_pldc_master", []() -> std::string {
       return bool_str(g_settings.payload_autostart_enabled);
     }},
    {"id_update_auto_check",
     []() -> std::string { return bool_str(g_settings.update_auto_check); }},
    {"id_pldc_post_autostart", []() -> std::string {
       return bool_str(
           aniketos::shellui::payload_center::post_install_autostart_enabled());
     }},
    {"id_disp_titleids",
     []() -> std::string { return bool_str(g_settings.display_tids); }},
    {"id_enable_fan_speed",
     []() -> std::string { return bool_str(g_settings.enable_fan_speed); }},
    {"id_rest_1", []() -> std::string {
       return int_str(static_cast<int>(g_settings.rest_mode_delay_seconds));
     }},
    {"id_fan_speed",
     []() -> std::string { return int_str(g_settings.fan_threshold); }},
    {"id_connect_server", []() -> std::string {
       return bool_str(g_settings.connect_server_enabled);
     }},
    {"id_connect_device_days", []() -> std::string {
       return int_str(g_settings.connect_server_device_days);
     }},
    {"id_connect_port",
     []() -> std::string { return int_str(g_settings.connect_server_port); }},
    {"id_account_override",
     []() -> std::string { return g_settings.account_override_id; }},
    {"id_connect_hostname",
     []() -> std::string { return g_settings.connect_server_hostname; }},
    {"id_connect_pin",
     []() -> std::string { return g_settings.connect_server_pin; }},
    {"id_connect_trust_all", []() -> std::string {
       return bool_str(g_settings.connect_server_trust_all);
     }},
    {"id_discord_presence", []() -> std::string {
       return bool_str(g_settings.discord_presence_enabled);
     }},
    {"id_discord_show",
     []() -> std::string { return int_str(g_settings.discord_presence_show); }},
    {"id_cheats_shortcut",
     []() -> std::string { return int_str(g_settings.cheats_shortcut_opt); }},
    {"id_cheats_mirror",
     []() -> std::string { return int_str(g_settings.cheats_mirror); }},
    {"id_ui_lang", []() -> std::string { return int_str(g_settings.ui_lang); }},
    {"id_debug_jb",
     []() -> std::string { return bool_str(g_settings.debug_app_jb_msg); }},
    {"id_x5guard_psn_blocker", []() -> std::string {
       return bool_str(g_settings.x5guard_psn_blocker);
     }},
    {"id_x5guard_diag_auto",
     []() -> std::string { return bool_str(g_settings.x5guard_diag_send); }},
    {"id_x5guard_dump",
     []() -> std::string { return bool_str(g_settings.x5guard_dumper); }},
    {"id_bt_audio_enabled",
     []() -> std::string { return bool_str(g_settings.bt_audio_enabled); }},
    {"id_x5guard_alerts",
     []() -> std::string { return bool_str(g_settings.x5guard_alerts); }},
    {"id_x5guard_dns",
     []() -> std::string { return bool_str(g_settings.x5guard_dns); }},
    {"id_debug_plugins",
     []() -> std::string { return bool_str(g_settings.pluginloader_notify); }},
    {"id_error_reports",
     []() -> std::string { return bool_str(g_settings.reports_send); }},
    {"id_app_jailbreak_enabled", []() -> std::string {
       return bool_str(g_settings.app_jailbreak_enabled);
     }},
    {"id_custom_game_opts", []() -> std::string {
       return bool_str(g_settings.aniketoshen_game_opts);
     }},
    {"id_cheats_visual_menu",
     []() -> std::string { return bool_str(g_settings.cheats_visual_menu); }},
    {"id_cheats_visual_render",
     []() -> std::string { return int_str(g_settings.cheats_visual_render); }},
    {"id_overlay_change_pos",
     []() -> std::string { return int_str(g_settings.overlay_pos); }},
    {"id_overlay_align",
     []() -> std::string { return int_str(g_settings.overlay_align); }},
    {"id_overlay_font_size",
     []() -> std::string { return int_str(g_settings.overlay_font_size); }},
    {"id_overlay_fps_order", []() -> std::string {
       return int_str(aniketos::overlay_metric_position(
           g_settings.overlay_order, aniketos::kOverlayMetricFps));
     }},
    {"id_overlay_cpu_order", []() -> std::string {
       return int_str(aniketos::overlay_metric_position(
           g_settings.overlay_order, aniketos::kOverlayMetricCpu));
     }},
    {"id_overlay_gpu_order", []() -> std::string {
       return int_str(aniketos::overlay_metric_position(
           g_settings.overlay_order, aniketos::kOverlayMetricGpu));
     }},
    {"id_overlay_ram_order", []() -> std::string {
       return int_str(aniketos::overlay_metric_position(
           g_settings.overlay_order, aniketos::kOverlayMetricMemory));
     }},
    {"id_overlay_ip_order", []() -> std::string {
       return int_str(aniketos::overlay_metric_position(
           g_settings.overlay_order, aniketos::kOverlayMetricIp));
     }},
    {"id_overlay_fan_order", []() -> std::string {
       return int_str(aniketos::overlay_metric_position(
           g_settings.overlay_order, aniketos::kOverlayMetricFan));
     }},
    {"id_toolbox_shortcut",
     []() -> std::string { return int_str(g_settings.toolbox_shortcut_opt); }},
};

bool try_exact_value(const std::string &id, std::string &out) {
  const auto found = std::ranges::find(kExactValues, id, &ExactValueEntry::id);
  if (found == std::end(kExactValues))
    return false;
  out = found->read();
  return true;
}

bool try_payload_control_value(const std::string &id, std::string &out) {
  constexpr std::string_view kRunPrefix = "id_payload_run_";
  if (!std::string_view(id).starts_with(kRunPrefix))
    return false;
  const std::string_view payload_id =
      std::string_view(id).substr(kRunPrefix.size());
  for (const auto &entry : g_ui.payloads_list) {
    if (entry.id != payload_id)
      continue;
    out = bool_str(shellui_payload_resolve_recorded_pid(entry.tid.c_str(),
                                                        nullptr, 0) > 1);
    return true;
  }
  return false;
}

bool try_cheat_value(const std::string &id, std::string &out) {
  bool enabled = false;
  if (!g_ui.cheat_toggle_value(id, &enabled))
    return false;
  out = bool_str(enabled);
  return true;
}

bool try_external_plugin_value(const std::string &id, std::string &out) {
  using aniketos::shellui::plugin_pages::kPluginAutoStartPrefix;
  using aniketos::shellui::plugin_pages::kPluginRunPrefix;
  using aniketos::shellui::plugin_pages::split_control_id;

  std::string plugin_id;
  bool is_run = false;
  if (split_control_id(id, kPluginRunPrefix, plugin_id, 9, 9)) {
    is_run = true;
  } else if (!split_control_id(id, kPluginAutoStartPrefix, plugin_id, 9, 9)) {
    return false;
  }
  const auto found = std::ranges::find(g_ui.external_plugins, plugin_id,
                                       &PluginInventoryItem::plugin_id);
  if (found == g_ui.external_plugins.end())
    return false;
  out = bool_str(is_run ? found->running : found->auto_start);
  return true;
}

bool try_external_sprx_value(const std::string &id, std::string &out) {
  return aniketos::shellui::external_sprx::control_value(id, out);
}

bool try_dynamic_control_value(const std::string &id, std::string &out) {
  return aniketos::shellui::dynamic_ui::resolve_control_value(id, out);
}

}

std::string resolve_toolbox_control_value(const std::string &id) {
  std::string value;
  if (try_payload_control_value(id, value) || try_exact_value(id, value) ||
      try_cheat_value(id, value) || try_external_plugin_value(id, value) ||
      try_external_sprx_value(id, value) ||
      kbm_toolbox::control_value(id, value) ||
      try_dynamic_control_value(id, value)) {
    return value;
  }
  return {};
}
