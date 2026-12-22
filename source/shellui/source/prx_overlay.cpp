/* Copyright (C) 2025 OnionHEN / LightningMods */

#include "aniketos_shell/core/shell_features.hpp"
#include "aniketos_ui/mono_property_cache.hpp"
#include "aniketos_ui/mono_reflect.hpp"
#include "external_symbols.hpp"
#include "hooked_funcs.hpp"
#include "overlay_layout.hpp"
#include "overlay_text_metrics.hpp"
#include "payload_progress.hpp"
#include "plugin_progress.hpp"
#include "update_progress.hpp"
#include "x5guard/diag.hpp"

#include <aniketos/fps_sample.h>
#include <aniketos/net.h>
#include <aniketos/settings.hpp>

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

extern OverlayLayout g_overlay_layout;
extern aniketos::Settings g_settings;

struct KernelTimespec {
  int64_t tv_sec;
  int64_t tv_nsec;
};

struct ProcStats {
  int32_t lo_data;
  uint32_t thread_id;
  KernelTimespec user_cpu_time;
  KernelTimespec system_cpu_time;
};

extern "C" {
int sceKernelGetSocSensorTemperature(int sensor_id, int *soc_temp);
int get_page_table_stats(int vm, int type, int *total, int *free);
int sceKernelGetCpuUsage(ProcStats *out, int32_t *size);
int sceKernelGetThreadName(uint32_t id, char *out);
int sceKernelGetCpuTemperature(int *cpu_temp);
int sceKernelClockGettime(int clock_id, KernelTimespec *tp);
int sceLncUtilKillAppWithReason(int app_id, int reason);
}

int KillAppWithReason_Hook(int app_id, int reason) {
  return sceLncUtilKillAppWithReason(app_id, reason);
}

namespace {

constexpr int kMaxProcThreads = 3072;
constexpr int kCpuCores = 8;
constexpr int kOverlayInitDelayFrames = 30;
constexpr int kOverlayUpdateIntervalFrames = 60;
constexpr int kFpsUpdateIntervalFrames = 2;
constexpr int kFullLayoutEveryCalls = 20;

constexpr int kClockIdMonotonic = 4;
constexpr int kVmSystem = 1;
constexpr int kPageTableRam = 1;
constexpr int kPageTableVram = 2;

struct ThreadSample {
  KernelTimespec current_time;
  int32_t thread_count;
  char padding[4];
  ProcStats threads[kMaxProcThreads];
};

ThreadSample s_cpu_banks[2];
float s_cpu_usage[kCpuCores] = {};
int s_ram_used = 0;
int s_vram_used = 0;
int s_vram_total = 0;

bool read_page_table_stats(int vm, int type, int *used, int *total) {
  int total_mb = 0;
  int free_mb = 0;
  if (get_page_table_stats(vm, type, &total_mb, &free_mb) != 0 ||
      total_mb <= 0 || free_mb < 0 || free_mb > total_mb)
    return false;
  if (used)
    *used = total_mb - free_mb;
  if (total)
    *total = total_mb;
  return true;
}

double clock_seconds(const KernelTimespec &time) {
  return static_cast<double>(time.tv_sec) +
         static_cast<double>(time.tv_nsec) / 1000000000.0;
}

double cpu_field_seconds(const KernelTimespec &time) {
  if (time.tv_sec < 0 || time.tv_sec > 1000000000 || time.tv_nsec < 0 ||
      time.tv_nsec >= 1000000)
    return 0.0;
  return static_cast<double>(time.tv_sec) +
         static_cast<double>(time.tv_nsec) / 1000000.0;
}

double thread_cpu_seconds(const ProcStats &stat) {
  return cpu_field_seconds(stat.user_cpu_time) +
         cpu_field_seconds(stat.system_cpu_time);
}

void calculate_cpu_usage(const uint32_t idle_tid[kCpuCores],
                         const ThreadSample *current,
                         const ThreadSample *previous,
                         float usage_out[kCpuCores]) {
  if (!current || !previous || current->thread_count <= 0 ||
      previous->thread_count <= 0)
    return;

  const double elapsed = clock_seconds(current->current_time) -
                         clock_seconds(previous->current_time);
  if (elapsed <= 0.0)
    return;

  const int current_count = current->thread_count < kMaxProcThreads
                                ? current->thread_count
                                : kMaxProcThreads;
  const int previous_count = previous->thread_count < kMaxProcThreads
                                 ? previous->thread_count
                                 : kMaxProcThreads;
  const ProcStats *current_idle[kCpuCores] = {};
  const ProcStats *previous_idle[kCpuCores] = {};

  for (int i = 0; i < current_count; ++i) {
    for (int core = 0; core < kCpuCores; ++core) {
      if (idle_tid[core] != 0 &&
          idle_tid[core] == current->threads[i].thread_id)
        current_idle[core] = &current->threads[i];
    }
  }
  for (int i = 0; i < previous_count; ++i) {
    for (int core = 0; core < kCpuCores; ++core) {
      if (idle_tid[core] != 0 &&
          idle_tid[core] == previous->threads[i].thread_id)
        previous_idle[core] = &previous->threads[i];
    }
  }

  for (int core = 0; core < kCpuCores; ++core) {
    if (!previous_idle[core] || !current_idle[core]) {
      usage_out[core] = 0.0f;
      continue;
    }
    double idle_ratio =
        (thread_cpu_seconds(*current_idle[core]) -
         thread_cpu_seconds(*previous_idle[core])) /
        elapsed;
    if (idle_ratio > 1.0)
      idle_ratio = 1.0;
    if (idle_ratio < 0.0)
      idle_ratio = 0.0;
    usage_out[core] = static_cast<float>((1.0 - idle_ratio) * 100.0);
  }
}

MonoClass *ui2_class(const char *name) {
  return mono_class_from_name(pui_img, "Sce.PlayStation.PUI.UI2", name);
}

using AniketosUI::MonoPropertyCache::Set;

MonoObject *find_label(const char *widget_name) {
  static MonoClass *scene_class = ui2_class("Scene");
  static MonoClass *widget_class = ui2_class("Widget");
  MonoObject *root = AniketosUI::MonoPropertyCache::Get<MonoObject *>(
      scene_class, Game, "RootWidget");
  MonoObject *(*find)(MonoObject *, MonoString *) =
      reinterpret_cast<decltype(find)>(
          AniketosUI::Reflect::Thunk(widget_class, "FindWidgetByName", 1));
  if (!root || !find)
    return nullptr;
  return find(root, mono_string_new(Root_Domain, widget_name));
}

void set_label_text(const char *widget_name, const char *text) {
  static MonoClass *label_class = ui2_class("Label");
  MonoObject *label = find_label(widget_name);
  if (label)
    Set(label_class, label, "Text", mono_string_new(Root_Domain, text));
}

void set_label_layout(const char *widget_name, float margin_left, float width) {
  static MonoClass *label_class = ui2_class("Label");
  static MonoClass *panel_class = ui2_class("Panel");
  MonoObject *label = find_label(widget_name);
  if (!label)
    return;

  char cell_name[96];
  std::snprintf(cell_name, sizeof(cell_name), "%s_cell", widget_name);
  MonoObject *cell = find_label(cell_name);
  if (cell) {
    Set(panel_class, cell, "X", margin_left);
    Set(panel_class, cell, "Y", g_overlay_layout.bar_y);
    Set(panel_class, cell, "Width", width);
    Set(panel_class, cell, "Height", g_overlay_layout.bar_h);
  }

  Set(label_class, label, "Width", width);
  Set(label_class, label, "HorizontalAlignment", 0);
  Set(label_class, label, "VerticalAlignment", 0);
  Set(label_class, label, "FitWidthToText", false);
  Set(label_class, label, "FitHeightToText", true);
  Set(label_class, label, "MaxLineCount", 1);
}

struct PlacedLabel {
  const char *id;
  std::string text;
  float x;
  float width;
};

std::vector<PlacedLabel> s_placed;
std::vector<PlacedLabel> s_placed_next;
int s_calls_since_full_layout = 0;

void layout_bar_labels(const char *fps_str, const char *cpu_temp,
                       const char *cpu_usage, const char *gpu_temp,
                       const char *gpu_usage, const char *ram_str,
                       const char *ip_str, const char *fan_str) {
  const float font_pt =
      static_cast<float>(aniketos::overlay_font_pt(g_settings.overlay_font_size));
  const float scale = font_pt / aniketos::overlay::kRefFontSize;
  const float pair_gap = 8.0f * scale;
  const float value_gap = 10.0f * scale;
  const float separator_gap = 10.0f * scale;
  const float after_separator_gap = 16.0f * scale;
  constexpr float kHiddenX = -4096.0f;

  struct Piece {
    const char *id;
    const char *text;
    float width;
    bool is_label;
    bool is_separator;
  };
  std::vector<Piece> pieces;
  pieces.reserve(24);

  struct GroupSpec {
    bool on;
    const char *id_label;
    const char *label;
    const char *id_value0;
    const char *value0;
    const char *id_value1;
    const char *value1;
    const char *id_separator;
  };
  GroupSpec specs[aniketos::kOverlayMetricCount]{};
  specs[aniketos::kOverlayMetricFps] = {
      g_settings.overlay_fps && fps_str,
      "id_fps_label",
      "FPS",
      "id_fps_value",
      fps_str,
      nullptr,
      nullptr,
      "id_fps_sep"};
  specs[aniketos::kOverlayMetricCpu] = {
      (g_settings.overlay_cpu || g_settings.all_cpu_usage) && cpu_temp,
      "id_cpu_label",
      "CPU",
      "id_cpu_temp_value",
      cpu_temp,
      "id_cpu_usage_value",
      cpu_usage,
      "id_cpu_sep"};
  specs[aniketos::kOverlayMetricGpu] = {
      g_settings.overlay_gpu && gpu_temp,
      "id_gpu_label",
      "GPU",
      "id_gpu_temp_value",
      gpu_temp,
      "id_gpu_usage_value",
      gpu_usage,
      "id_gpu_sep"};
  specs[aniketos::kOverlayMetricMemory] = {
      g_settings.overlay_ram && ram_str,
      "id_ram_label",
      "RAM",
      "id_ram_value",
      ram_str,
      nullptr,
      nullptr,
      "id_ram_sep"};
  specs[aniketos::kOverlayMetricIp] = {
      g_settings.overlay_ip && ip_str,
      "id_ip_label",
      "IP",
      "id_ip_value",
      ip_str,
      nullptr,
      nullptr,
      "id_ip_sep"};
  specs[aniketos::kOverlayMetricFan] = {
      g_settings.overlay_fan && fan_str,
      "id_fan_label",
      "FAN",
      "id_fan_value",
      fan_str,
      nullptr,
      nullptr,
      "id_fan_sep"};

  auto order = g_settings.overlay_order;
  aniketos::overlay_normalize_order(order);
  std::vector<const GroupSpec *> groups;
  groups.reserve(aniketos::kOverlayMetricCount);
  for (int metric : order) {
    const GroupSpec &spec = specs[metric];
    if (spec.on && spec.value0 && spec.value0[0])
      groups.push_back(&spec);
  }
  for (std::size_t group_index = 0; group_index < groups.size();
       ++group_index) {
    const GroupSpec &group = *groups[group_index];
    pieces.push_back({group.id_label, group.label,
                      aniketos::overlay::estimate_text_width(group.label,
                                                             font_pt),
                      true, false});
    pieces.push_back({group.id_value0, group.value0,
                      aniketos::overlay::estimate_text_width(group.value0,
                                                             font_pt),
                      false, false});
    if (group.id_value1 && group.value1 && group.value1[0])
      pieces.push_back({group.id_value1, group.value1,
                        aniketos::overlay::estimate_text_width(group.value1,
                                                               font_pt),
                        false, false});
    if (group_index + 1 < groups.size())
      pieces.push_back({group.id_separator, "|",
                        aniketos::overlay::estimate_text_width("|", font_pt),
                        false, true});
  }

  auto gap_after = [&](std::size_t index) -> float {
    if (index + 1 >= pieces.size())
      return 0.0f;
    if (pieces[index].is_label)
      return pair_gap;
    if (pieces[index].is_separator)
      return after_separator_gap;
    if (pieces[index + 1].is_separator)
      return separator_gap;
    if (pieces[index + 1].is_label)
      return after_separator_gap;
    return value_gap;
  };

  float total = 0.0f;
  for (std::size_t i = 0; i < pieces.size(); ++i) {
    total += pieces[i].width;
    total += gap_after(i);
  }

  const float screen_width = g_overlay_layout.bar_w;
  if (screen_width <= 1.0f)
    return;
  float x = aniketos::overlay::pack_origin(
      screen_width, total,
      aniketos::overlay::bar_align_from_value(g_settings.overlay_align));

  s_placed_next.clear();
  for (std::size_t i = 0; i < pieces.size(); ++i) {
    s_placed_next.push_back(
        {pieces[i].id, pieces[i].text, x, pieces[i].width});
    x += pieces[i].width + gap_after(i);
  }
  bool same_geometry =
      s_placed.size() == s_placed_next.size() &&
      ++s_calls_since_full_layout < kFullLayoutEveryCalls;
  for (std::size_t i = 0; same_geometry && i < s_placed.size(); ++i) {
    same_geometry =
        std::strcmp(s_placed[i].id, s_placed_next[i].id) == 0 &&
        s_placed[i].x == s_placed_next[i].x &&
        s_placed[i].width == s_placed_next[i].width;
  }
  if (same_geometry) {
    for (std::size_t i = 0; i < s_placed.size(); ++i) {
      if (s_placed[i].text == s_placed_next[i].text)
        continue;
      set_label_text(s_placed_next[i].id, s_placed_next[i].text.c_str());
      s_placed[i].text = s_placed_next[i].text;
    }
    return;
  }
  s_placed.swap(s_placed_next);
  s_calls_since_full_layout = 0;

  static const char *const kAllWidgetIds[] = {
      "id_fps_label",        "id_fps_value",        "id_fps_sep",
      "id_cpu_label",        "id_cpu_temp_value",   "id_cpu_usage_value",
      "id_cpu_sep",          "id_gpu_label",        "id_gpu_temp_value",
      "id_gpu_usage_value",  "id_gpu_sep",          "id_ram_label",
      "id_ram_value",        "id_ram_sep",          "id_ip_label",
      "id_ip_value",         "id_ip_sep",           "id_fan_label",
      "id_fan_value",        "id_fan_sep",
  };
  for (const char *id : kAllWidgetIds)
    set_label_layout(id, kHiddenX, 0.0f);

  for (const PlacedLabel &placed : s_placed) {
    set_label_layout(placed.id, placed.x, placed.width);
    set_label_text(placed.id, placed.text.c_str());
  }
}

void discover_idle_thread_ids(uint32_t idle_tid[kCpuCores]) {
  for (int core = 0; core < kCpuCores; ++core)
    idle_tid[core] = 0;

  ProcStats *stats = s_cpu_banks[0].threads;
  int32_t count = kMaxProcThreads;
  if (sceKernelGetCpuUsage(stats, &count) || count <= 0)
    return;
  if (count > kMaxProcThreads)
    count = kMaxProcThreads;

  char thread_name[0x40] = {};
  for (int i = 0; i < count; ++i) {
    int core = 0;
    if (!sceKernelGetThreadName(stats[i].thread_id, thread_name)) {
      thread_name[sizeof(thread_name) - 1] = '\0';
      if (std::sscanf(thread_name, "SceIdleCpu%d", &core) == 1 && core >= 0 &&
          core < kCpuCores)
        idle_tid[core] = stats[i].thread_id;
    }
  }
}

bool init_overlay_once(uint32_t idle_tid[kCpuCores]) {
  X5Guard::Diag::Scope scope("Overlay");
  MonoObject *root = Get_Property<MonoObject *>(
      pui_img, "Sce.PlayStation.PUI.UI2", "Scene", Game, "RootWidget");
  if (!root)
    return false;

  float screen_w = 0.0f;
  float screen_h = 0.0f;
  if (!resolve_root_dimensions(root, &screen_w, &screen_h))
    return false;

  apply_overlay_layout(screen_w, screen_h);
  discover_idle_thread_ids(idle_tid);
  if (!g_settings.overlay_enabled)
    return true;

  RemoveGameWidget(REMOVE_ALL_OVERLAYS);
  bool widgets_ready = true;
  const struct {
    bool enabled;
    CreateWidget widget;
  } overlays[] = {
      {g_settings.overlay_fps, CREATE_FPS_OVERLAY},
      {g_settings.overlay_cpu || g_settings.all_cpu_usage, CREATE_CPU_OVERLAY},
      {g_settings.overlay_gpu, CREATE_GPU_OVERLAY},
      {g_settings.overlay_ram, CREATE_RAM_OVERLAY},
      {g_settings.overlay_ip, CREATE_IP_OVERLAY},
      {g_settings.overlay_fan, CREATE_FAN_OVERLAY},
  };
  for (const auto &overlay : overlays) {
    if (overlay.enabled && !CreateGameWidget(overlay.widget))
      widgets_ready = false;
  }
  if (!widgets_ready) {
    RemoveGameWidget(REMOVE_ALL_OVERLAYS);
    return false;
  }

  layout_bar_labels(
      g_settings.overlay_fps ? "--" : nullptr,
      (g_settings.overlay_cpu || g_settings.all_cpu_usage) ? "--C" : nullptr,
      (g_settings.overlay_cpu || g_settings.all_cpu_usage) ? "--%" : nullptr,
      g_settings.overlay_gpu ? "--C" : nullptr,
      g_settings.overlay_gpu ? "--%" : nullptr,
      g_settings.overlay_ram ? "---- MB" : nullptr,
      g_settings.overlay_ip ? "---.---.---.---" : nullptr,
      g_settings.overlay_fan ? "--%" : nullptr);
  return true;
}

bool sample_cpu_usage(const uint32_t idle_tid[kCpuCores], int &current_bank,
                      char *cpu_usage, size_t cpu_usage_size) {
  if (!g_settings.overlay_cpu && !g_settings.all_cpu_usage)
    return false;

  constexpr int kMaxAttempts = 4;
  for (int attempt = 0; attempt < kMaxAttempts; ++attempt) {
    ThreadSample &next = s_cpu_banks[current_bank];
    next.thread_count = kMaxProcThreads;
    if (sceKernelGetCpuUsage(next.threads, &next.thread_count))
      continue;
    if (sceKernelClockGettime(kClockIdMonotonic, &next.current_time) != 0)
      continue;

    const int sampled_bank = current_bank;
    current_bank = !current_bank;
    if (s_cpu_banks[current_bank].thread_count <= 0)
      break;

    calculate_cpu_usage(idle_tid, &s_cpu_banks[sampled_bank],
                        &s_cpu_banks[current_bank], s_cpu_usage);
    if (g_settings.all_cpu_usage) {
      std::snprintf(cpu_usage, cpu_usage_size,
                    "%2.0f%% %2.0f%% %2.0f%% %2.0f%% %2.0f%% %2.0f%% %2.0f%% "
                    "%2.0f%%",
                    s_cpu_usage[0], s_cpu_usage[1], s_cpu_usage[2],
                    s_cpu_usage[3], s_cpu_usage[4], s_cpu_usage[5],
                    s_cpu_usage[6], s_cpu_usage[7]);
    } else {
      float avg = 0.0f;
      for (int i = 0; i < kCpuCores; ++i)
        avg += s_cpu_usage[i];
      avg /= static_cast<float>(kCpuCores);
      std::snprintf(cpu_usage, cpu_usage_size, "%.0f%%", avg);
    }
    return true;
  }
  std::snprintf(cpu_usage, cpu_usage_size, "--%%");
  return false;
}

void format_fps_text(char *buf, size_t buf_size) {
  if (!buf || buf_size == 0)
    return;
  AniketosFpsSample sample{};
  if (aniketos_fps_read(&sample) == 0 && sample.valid && sample.fps >= 1.0f) {
    if (sample.fps >= 100.0f)
      std::snprintf(buf, buf_size, "%.0f", sample.fps);
    else
      std::snprintf(buf, buf_size, "%.1f", sample.fps);
  } else {
    std::snprintf(buf, buf_size, "--");
  }
}

void update_overlay_metrics(const uint32_t idle_tid[kCpuCores],
                            int &current_bank, char *cpu_temp,
                            size_t cpu_temp_size, char *cpu_usage,
                            size_t cpu_usage_size, char *gpu_temp,
                            size_t gpu_temp_size, char *gpu_usage,
                            size_t gpu_usage_size, char *ram_str,
                            size_t ram_size, char *ip_address, size_t ip_size,
                            char *fan_str, size_t fan_size) {
  if (!g_settings.overlay_enabled)
    return;

  sample_cpu_usage(idle_tid, current_bank, cpu_usage, cpu_usage_size);

  if (g_settings.overlay_ram) {
    if (read_page_table_stats(kVmSystem, kPageTableRam, &s_ram_used, nullptr))
      std::snprintf(ram_str, ram_size, "%d MB", s_ram_used);
    else
      std::snprintf(ram_str, ram_size, "---- MB");
  }

  if (g_settings.overlay_gpu) {
    int soc_temp = 0;
    if (sceKernelGetSocSensorTemperature(0, &soc_temp) == 0)
      std::snprintf(gpu_temp, gpu_temp_size, "%dC", soc_temp);
    else
      std::snprintf(gpu_temp, gpu_temp_size, "--C");
    if (read_page_table_stats(kVmSystem, kPageTableVram, &s_vram_used,
                              &s_vram_total)) {
      const float vram_percent =
          s_vram_total > 0 ? static_cast<float>(s_vram_used) * 100.0f /
                                 static_cast<float>(s_vram_total)
                           : 0.0f;
      std::snprintf(gpu_usage, gpu_usage_size, "%.0f%%", vram_percent);
    } else {
      std::snprintf(gpu_usage, gpu_usage_size, "--%%");
    }
  }

  if (g_settings.overlay_ip)
    (void)aniketos_net_get_ip_address(ip_address, ip_size);

  if (g_settings.overlay_cpu || g_settings.all_cpu_usage) {
    int cpu_t = 0;
    if (sceKernelGetCpuTemperature(&cpu_t) == 0)
      std::snprintf(cpu_temp, cpu_temp_size, "%dC", cpu_t);
    else
      std::snprintf(cpu_temp, cpu_temp_size, "--C");
  }

  if (g_settings.overlay_fan) {
    uint16_t duty = 0;
    uint64_t chassis = 0;
    if (sceKernelGetCurrentFanDuty &&
        sceKernelGetCurrentFanDuty(&duty, &chassis) == 0) {
      std::snprintf(fan_str, fan_size, "%.0f%%",
                    static_cast<double>(duty) * 100.0 / 1024.0);
    } else {
      std::snprintf(fan_str, fan_size, "--%%");
    }
  }
}

}

void OnRender_Hook(MonoObject *instance) {
  if (!shellui_hooks_are_ready()) {
    if (OnRender_orig)
      OnRender_orig(instance);
    return;
  }

  shellui_poll_home_reload();
  ShellFeatures::BeforeNativeFrame();
  ShellFeatures::AfterNativeFrame after_native_frame;

  static bool inited = false;
  static uint32_t idle_thread_id[kCpuCores] = {};
  static int current_bank = 0;
  static int frames_until_update = 0;
  static int frames_until_fps = 0;
  static int frames_until_init = kOverlayInitDelayFrames;
  static char gpu_temp[32] = {};
  static char gpu_usage[32] = {};
  static char cpu_temp[32] = {};
  static char cpu_usage[120] = {};
  static char ram_str[32] = {};
  static char ip_address[64] = {};
  static char fan_str[32] = "--%";
  static char fps_str[16] = "--";

  if (!inited) {
    if (frames_until_init > 0) {
      --frames_until_init;
    } else if (init_overlay_once(idle_thread_id)) {
      inited = true;
    }
    if (!inited) {
      OnRender_orig(instance);
      return;
    }
  }

  if (frames_until_update <= 0) {
    update_overlay_metrics(idle_thread_id, current_bank, cpu_temp,
                           sizeof(cpu_temp), cpu_usage, sizeof(cpu_usage),
                           gpu_temp, sizeof(gpu_temp), gpu_usage,
                           sizeof(gpu_usage), ram_str, sizeof(ram_str),
                           ip_address, sizeof(ip_address), fan_str,
                           sizeof(fan_str));
    frames_until_update = kOverlayUpdateIntervalFrames - 1;
  } else {
    --frames_until_update;
  }

  if (!g_settings.overlay_enabled) {
    s_placed.clear();
  } else if (frames_until_fps <= 0) {
    if (g_settings.overlay_fps)
      format_fps_text(fps_str, sizeof(fps_str));
    else
      fps_str[0] = '\0';
    layout_bar_labels(
        g_settings.overlay_fps ? fps_str : nullptr,
        (g_settings.overlay_cpu || g_settings.all_cpu_usage) ? cpu_temp
                                                             : nullptr,
        (g_settings.overlay_cpu || g_settings.all_cpu_usage) ? cpu_usage
                                                             : nullptr,
        g_settings.overlay_gpu ? gpu_temp : nullptr,
        g_settings.overlay_gpu ? gpu_usage : nullptr,
        g_settings.overlay_ram ? ram_str : nullptr,
        g_settings.overlay_ip ? ip_address : nullptr,
        g_settings.overlay_fan ? fan_str : nullptr);
    frames_until_fps = kFpsUpdateIntervalFrames - 1;
  } else {
    --frames_until_fps;
  }

  OnRender_orig(instance);

  shellui_poll_cheat_progress();
  shellui_poll_plugin_progress();
  shellui_poll_payload_progress();
  shellui_poll_update_progress();
}
