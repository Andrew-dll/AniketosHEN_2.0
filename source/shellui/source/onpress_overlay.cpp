/* Copyright (C) 2025 OnionHEN / LightningMods — OnPress overlay domain */
#include "onpress.hpp"

#include <cstdlib>

static void rebuild_overlay_bar() {
  RemoveGameWidget(REMOVE_ALL_OVERLAYS);
  apply_overlay_layout();
  if (!g_settings.overlay_enabled) {
    return;
  }
  if (g_settings.overlay_fps) {
    CreateGameWidget(CREATE_FPS_OVERLAY);
  }
  if (g_settings.overlay_cpu || g_settings.all_cpu_usage) {
    CreateGameWidget(CREATE_CPU_OVERLAY);
  }
  if (g_settings.overlay_gpu) {
    CreateGameWidget(CREATE_GPU_OVERLAY);
  }
  if (g_settings.overlay_ram) {
    CreateGameWidget(CREATE_RAM_OVERLAY);
  }
  if (g_settings.overlay_ip) {
    CreateGameWidget(CREATE_IP_OVERLAY);
  }
  if (g_settings.overlay_fan) {
    CreateGameWidget(CREATE_FAN_OVERLAY);
  }
}

static OnPressResult toggle_overlay_flag(OnPressContext &ctx, bool &flag) {
  if (atoi(ctx.value.c_str()) == flag) {
    return OnPressResult::EarlyReturn;
  }
  flag = !flag;
  rebuild_overlay_bar();
  ctx.reload_main = true;
  return OnPressResult::Handled;
}

static OnPressResult id_overlay_enabled(OnPressContext &ctx) {
  return toggle_overlay_flag(ctx, g_settings.overlay_enabled);
}

static OnPressResult id_overlay_background(OnPressContext &ctx) {
  return toggle_overlay_flag(ctx, g_settings.overlay_background);
}

static OnPressResult id_overlay_gpu(OnPressContext &ctx) {
  return toggle_overlay_flag(ctx, g_settings.overlay_gpu);
}

static OnPressResult id_overlay_cpu(OnPressContext &ctx) {
  const int requested = atoi(ctx.value.c_str());
  if (requested == g_settings.overlay_cpu) {
    return OnPressResult::EarlyReturn;
  }
  if (requested == 0 && g_settings.all_cpu_usage) {
    notify("notify.overlay.disable_cpu_first");
    return OnPressResult::EarlyReturn;
  }
  g_settings.overlay_cpu = !g_settings.overlay_cpu;
  rebuild_overlay_bar();
  ctx.reload_main = true;
  return OnPressResult::Handled;
}

static OnPressResult id_overlay_fps(OnPressContext &ctx) {
  return toggle_overlay_flag(ctx, g_settings.overlay_fps);
}

static OnPressResult id_overlay_ram(OnPressContext &ctx) {
  return toggle_overlay_flag(ctx, g_settings.overlay_ram);
}

static OnPressResult id_overlay_ip(OnPressContext &ctx) {
  return toggle_overlay_flag(ctx, g_settings.overlay_ip);
}

static OnPressResult id_overlay_fan(OnPressContext &ctx) {
  return toggle_overlay_flag(ctx, g_settings.overlay_fan);
}

static OnPressResult id_all_cpu_usage(OnPressContext &ctx) {
  const int requested = atoi(ctx.value.c_str());
  if (g_settings.all_cpu_usage == requested) {
    return OnPressResult::EarlyReturn;
  }
  if (!g_settings.overlay_cpu) {
    notify("notify.overlay.enable_cpu_first");
    return OnPressResult::EarlyReturn;
  }
  g_settings.all_cpu_usage = !g_settings.all_cpu_usage;
  rebuild_overlay_bar();
  ctx.reload_main = true;
  return OnPressResult::Handled;
}

static OnPressResult id_overlay_change_pos(OnPressContext &ctx) {
  const int position = atoi(ctx.value.c_str());
  if (position == g_settings.overlay_pos) {
    return OnPressResult::EarlyReturn;
  }
  g_settings.overlay_pos = position;
  rebuild_overlay_bar();
  ctx.reload_main = true;
  return OnPressResult::Handled;
}

static OnPressResult id_overlay_align(OnPressContext &ctx) {
  const int align = atoi(ctx.value.c_str());
  if (align == g_settings.overlay_align) {
    return OnPressResult::EarlyReturn;
  }
  g_settings.overlay_align = align;
  rebuild_overlay_bar();
  ctx.reload_main = true;
  return OnPressResult::Handled;
}

static OnPressResult id_overlay_font_size(OnPressContext &ctx) {
  const int size = atoi(ctx.value.c_str());
  if (size == g_settings.overlay_font_size) {
    return OnPressResult::EarlyReturn;
  }
  if (size != aniketos::kOverlayFontSmall &&
      size != aniketos::kOverlayFontMedium &&
      size != aniketos::kOverlayFontLarge) {
    return OnPressResult::EarlyReturn;
  }
  g_settings.overlay_font_size = size;
  rebuild_overlay_bar();
  ctx.reload_main = true;
  return OnPressResult::Handled;
}

static OnPressResult overlay_set_order(OnPressContext &ctx, int metric) {
  const int position = atoi(ctx.value.c_str());
  const int current =
      aniketos::overlay_metric_position(g_settings.overlay_order, metric);
  if (position == current) {
    return OnPressResult::EarlyReturn;
  }
  if (position < 1 || position > aniketos::kOverlayMetricCount) {
    return OnPressResult::EarlyReturn;
  }
  aniketos::overlay_move_metric(g_settings.overlay_order, metric, position);
  rebuild_overlay_bar();
  ctx.reload_main = true;
  return OnPressResult::Handled;
}

static OnPressResult id_overlay_fps_order(OnPressContext &ctx) {
  return overlay_set_order(ctx, aniketos::kOverlayMetricFps);
}

static OnPressResult id_overlay_cpu_order(OnPressContext &ctx) {
  return overlay_set_order(ctx, aniketos::kOverlayMetricCpu);
}

static OnPressResult id_overlay_gpu_order(OnPressContext &ctx) {
  return overlay_set_order(ctx, aniketos::kOverlayMetricGpu);
}

static OnPressResult id_overlay_ram_order(OnPressContext &ctx) {
  return overlay_set_order(ctx, aniketos::kOverlayMetricMemory);
}

static OnPressResult id_overlay_ip_order(OnPressContext &ctx) {
  return overlay_set_order(ctx, aniketos::kOverlayMetricIp);
}

static OnPressResult id_overlay_fan_order(OnPressContext &ctx) {
  return overlay_set_order(ctx, aniketos::kOverlayMetricFan);
}

static const OnPressExactEntry kExact[] = {
    {"id_overlay_enabled", id_overlay_enabled},
    {"id_overlay_background", id_overlay_background},
    {"id_overlay_gpu", id_overlay_gpu},
    {"id_overlay_cpu", id_overlay_cpu},
    {"id_overlay_fps", id_overlay_fps},
    {"id_overlay_ram", id_overlay_ram},
    {"id_overlay_ip", id_overlay_ip},
    {"id_overlay_fan", id_overlay_fan},
    {"id_all_cpu_usage", id_all_cpu_usage},
    {"id_overlay_change_pos", id_overlay_change_pos},
    {"id_overlay_align", id_overlay_align},
    {"id_overlay_font_size", id_overlay_font_size},
    {"id_overlay_fps_order", id_overlay_fps_order},
    {"id_overlay_cpu_order", id_overlay_cpu_order},
    {"id_overlay_gpu_order", id_overlay_gpu_order},
    {"id_overlay_ram_order", id_overlay_ram_order},
    {"id_overlay_ip_order", id_overlay_ip_order},
    {"id_overlay_fan_order", id_overlay_fan_order},
};

const OnPressExactEntry *onpress_overlay_exact(size_t *count) {
  *count = sizeof(kExact) / sizeof(kExact[0]);
  return kExact;
}
