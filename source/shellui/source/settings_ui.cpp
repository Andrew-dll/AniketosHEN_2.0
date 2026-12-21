/* Copyright (C) 2025 OnionHEN / LightningMods */

#include "hooked_funcs.hpp"
#include "toolbox_i18n.hpp"
#include "x5guard/diag.hpp"
#include <aniketos/ready.h>
#include "ipc.hpp"
#include <aniketos/settings.hpp>

void apply_overlay_layout() {
  aniketos::overlay::Metrics metrics{};
  metrics.enabled = g_settings.overlay_enabled;
  metrics.show_fps = g_settings.overlay_fps;
  metrics.show_cpu = g_settings.overlay_cpu;
  metrics.show_gpu = g_settings.overlay_gpu;
  metrics.show_ram = g_settings.overlay_ram;
  metrics.show_ip = g_settings.overlay_ip;
  metrics.show_fan = g_settings.overlay_fan;
  metrics.per_core_cpu = g_settings.all_cpu_usage;
  metrics.font_size_pt =
      aniketos::overlay_font_pt(g_settings.overlay_font_size);
  metrics.order = g_settings.overlay_order;
  g_overlay_layout = aniketos::overlay::compute_overlay_layout(
      g_overlay_layout.screen_w, g_overlay_layout.screen_h,
      aniketos::overlay::bar_edge_from_pos(g_settings.overlay_pos),
      aniketos::overlay::bar_align_from_value(g_settings.overlay_align),
      metrics);
}

void apply_overlay_layout(float screen_w, float screen_h) {
  g_overlay_layout.screen_w = screen_w;
  g_overlay_layout.screen_h = screen_h;
  apply_overlay_layout();
}

bool LoadSettings() {
  aniketos::Settings settings{};
  if (!aniketos::settings_load(&settings)) {
    X5Guard::Diag::Note(X5Guard::Diag::Kind::File, "config.ini", false,
                        "defaults used", "Settings");
  }

  g_settings = settings;
  toolbox_i18n::apply_system_or_ui_lang(settings.ui_lang);
  aniketos_ready_clear(ANIKETOS_FLAG_FPS_OVERLAY);
  apply_overlay_layout();
  return true;
}

bool SaveSettings() {
  aniketos::Settings saved = g_settings;
  return aniketos::settings_save(saved);
}

void settings_commit(bool reload_main, bool reload_util) {
  if (!SaveSettings())
    return;
  if (reload_main)
    IPC_Client::getInstance(false).Reload_Daemon_Settings();
  if (reload_util)
    IPC_Client::getInstance(true).Reload_Daemon_Settings();
}
