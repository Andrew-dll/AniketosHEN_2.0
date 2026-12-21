/* Copyright (C) 2025 OnionHEN / LightningMods */

#include "hooked_funcs.hpp"
#include "external_symbols.hpp"
#include "shellui_state.hpp"
#include "x5guard/diag.hpp"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

bool resolve_root_dimensions(MonoObject *root, float *screen_w,
                             float *screen_h) {
  if (!root || !screen_w || !screen_h)
    return false;

  if (std::isfinite(g_overlay_layout.screen_w) &&
      std::isfinite(g_overlay_layout.screen_h) &&
      g_overlay_layout.screen_w > 1.0f && g_overlay_layout.screen_h > 1.0f) {
    *screen_w = g_overlay_layout.screen_w;
    *screen_h = g_overlay_layout.screen_h;
    return true;
  }

  MonoClass *widget_class =
      mono_class_from_name(pui_img, "Sce.PlayStation.PUI.UI2", "Widget");
  if (!widget_class)
    return false;

  const float width = Get_Property<float>(widget_class, root, "Width");
  const float height = Get_Property<float>(widget_class, root, "Height");
  if (!std::isfinite(width) || !std::isfinite(height) || width <= 1.0f ||
      height <= 1.0f)
    return false;

  *screen_w = width;
  *screen_h = height;
  return true;
}

namespace {

constexpr const char *kUiNamespace = "Sce.PlayStation.PUI.UI2";
constexpr const char *kBgPanelName = "id_onion_overlay_bg";

constexpr int kFontStyleBold = 1;
constexpr int kFontWeightBlack = 900;

constexpr float kFirstValueX = 46.0f;
constexpr float kSecondValueX = 102.0f;
constexpr float kIpValueX = 34.0f;

constexpr float kCpuR = 102.0f / 255.0f, kCpuG = 1.0f,
                kCpuB = 102.0f / 255.0f;
constexpr float kGpuR = 179.0f / 255.0f, kGpuG = 102.0f / 255.0f, kGpuB = 1.0f;
constexpr float kRamR = 1.0f, kRamG = 179.0f / 255.0f, kRamB = 77.0f / 255.0f;
constexpr float kNetR = 128.0f / 255.0f, kNetG = 179.0f / 255.0f, kNetB = 1.0f;
constexpr float kFanR = 51.0f / 255.0f, kFanG = 224.0f / 255.0f, kFanB = 1.0f;
constexpr float kFpsR = 1.0f, kFpsG = 230.0f / 255.0f, kFpsB = 0.0f;
constexpr float kValueR = 1.0f, kValueG = 1.0f, kValueB = 1.0f;
constexpr float kSeparatorR = 0.75f, kSeparatorG = 0.75f, kSeparatorB = 0.75f;
constexpr float kBgR = 0.0f, kBgG = 0.0f, kBgB = 0.0f,
                kBgA = 180.0f / 255.0f;
constexpr float kAlpha = 1.0f;

constexpr int kHorizontalAlignLeft = 0;
constexpr int kVerticalAlignTop = 0;
constexpr float kInitialLabelWidth = 500.0f;

void push_label(std::vector<WidgetConfig> &out, const char *id, float x,
                float y, const char *text, float r, float g, float b) {
  out.push_back({id, x, y, text, kHorizontalAlignLeft, r, g, b, kAlpha});
}

void append_separator(std::vector<WidgetConfig> &out, const char *id, float x,
                      float y) {
  push_label(out, id, x, y, "|", kSeparatorR, kSeparatorG, kSeparatorB);
}

void append_fps(std::vector<WidgetConfig> &out) {
  const float x = g_overlay_layout.overlay_fps_x;
  const float y = g_overlay_layout.overlay_fps_y;
  push_label(out, "id_fps_label", x, y, "FPS", kFpsR, kFpsG, kFpsB);
  push_label(out, "id_fps_value", x + kFirstValueX, y, "--", kValueR, kValueG,
             kValueB);
  append_separator(out, "id_fps_sep", x + kFirstValueX + 56.0f, y);
}

void append_cpu(std::vector<WidgetConfig> &out) {
  const float x = g_overlay_layout.overlay_cpu_x;
  const float y = g_overlay_layout.overlay_cpu_y;
  push_label(out, "id_cpu_label", x, y, "CPU", kCpuR, kCpuG, kCpuB);
  push_label(out, "id_cpu_temp_value", x + kFirstValueX, y, "--C", kValueR,
             kValueG, kValueB);
  push_label(out, "id_cpu_usage_value", x + kSecondValueX, y, "--%", kValueR,
             kValueG, kValueB);
  append_separator(out, "id_cpu_sep", x + kSecondValueX + 56.0f, y);
}

void append_gpu(std::vector<WidgetConfig> &out) {
  const float x = g_overlay_layout.overlay_gpu_x;
  const float y = g_overlay_layout.overlay_gpu_y;
  push_label(out, "id_gpu_label", x, y, "GPU", kGpuR, kGpuG, kGpuB);
  push_label(out, "id_gpu_temp_value", x + kFirstValueX, y, "--C", kValueR,
             kValueG, kValueB);
  push_label(out, "id_gpu_usage_value", x + kSecondValueX, y, "--%", kValueR,
             kValueG, kValueB);
  append_separator(out, "id_gpu_sep", x + kSecondValueX + 56.0f, y);
}

void append_ram(std::vector<WidgetConfig> &out) {
  const float x = g_overlay_layout.overlay_ram_x;
  const float y = g_overlay_layout.overlay_ram_y;
  push_label(out, "id_ram_label", x, y, "RAM", kRamR, kRamG, kRamB);
  push_label(out, "id_ram_value", x + kFirstValueX, y, "---- MB", kValueR,
             kValueG, kValueB);
  append_separator(out, "id_ram_sep", x + kFirstValueX + 80.0f, y);
}

void append_ip(std::vector<WidgetConfig> &out) {
  const float x = g_overlay_layout.overlay_ip_x;
  const float y = g_overlay_layout.overlay_ip_y;
  push_label(out, "id_ip_label", x, y, "IP", kNetR, kNetG, kNetB);
  push_label(out, "id_ip_value", x + kIpValueX, y, "---.---.---.---", kValueR,
             kValueG, kValueB);
  append_separator(out, "id_ip_sep", x + kIpValueX + 160.0f, y);
}

void append_fan(std::vector<WidgetConfig> &out) {
  const float x = g_overlay_layout.overlay_fan_x;
  const float y = g_overlay_layout.overlay_fan_y;
  push_label(out, "id_fan_label", x, y, "FAN", kFanR, kFanG, kFanB);
  push_label(out, "id_fan_value", x + kFirstValueX, y, "--%", kValueR, kValueG,
             kValueB);
  append_separator(out, "id_fan_sep", x + kFirstValueX + 56.0f, y);
}

const std::vector<const char *> kAllOverlayNames = {
    kBgPanelName,
    "id_fps_label",      "id_fps_value",       "id_fps_sep",
    "id_gpu_temp_value", "id_gpu_usage_value", "id_gpu_label", "id_gpu_sep",
    "id_cpu_label",      "id_cpu_temp_value",  "id_cpu_usage_value",
    "id_cpu_sep",
    "id_ram_label",      "id_ram_value",       "id_ram_sep",
    "id_ip_label",       "id_ip_value",        "id_ip_sep",
    "id_fan_label",      "id_fan_value",       "id_fan_sep",
};

MonoObject *find_root_widget() {
  if (!pui_img || !Game)
    return nullptr;
  return Get_Property<MonoObject *>(pui_img, kUiNamespace, "Scene", Game,
                                    "RootWidget");
}

void remove_named(MonoObject *root, const char *name) {
  if (!root || !name)
    return;
  MonoClass *widget_class =
      mono_class_from_name(pui_img, kUiNamespace, "Widget");
  if (!widget_class)
    return;
  MonoObject *child = Invoke<MonoObject *>(
      pui_img, widget_class, root, "FindWidgetByName",
      mono_string_new(Root_Domain, name));
  if (child)
    Invoke<void>(pui_img, widget_class, child, "RemoveFromParent");
}

void remove_metric_cell(MonoObject *root, const char *label_name) {
  if (!root || !label_name)
    return;
  char cell_name[96];
  std::snprintf(cell_name, sizeof(cell_name), "%s_cell", label_name);
  MonoClass *widget_class =
      mono_class_from_name(pui_img, kUiNamespace, "Widget");
  if (!widget_class)
    return;
  MonoObject *cell = Invoke<MonoObject *>(
      pui_img, widget_class, root, "FindWidgetByName",
      mono_string_new(Root_Domain, cell_name));
  if (cell)
    Invoke<void>(pui_img, widget_class, cell, "RemoveFromParent");
  else
    remove_named(root, label_name);
}

MonoObject *create_metric_cell(MonoObject *root, const char *label_name,
                               float x) {
  if (!root || !label_name)
    return nullptr;
  MonoClass *panel_class =
      mono_class_from_name(pui_img, kUiNamespace, "Panel");
  if (!panel_class)
    return nullptr;

  MonoObject *cell = New_Object(panel_class);
  if (!cell)
    return nullptr;
  mono_runtime_object_init(cell);

  char cell_name[96];
  std::snprintf(cell_name, sizeof(cell_name), "%s_cell", label_name);
  Set_Property(panel_class, cell, "Name",
               mono_string_new(Root_Domain, cell_name));
  Set_Property(panel_class, cell, "X", x);
  Set_Property(panel_class, cell, "Y", g_overlay_layout.bar_y);
  Set_Property(panel_class, cell, "Width", kInitialLabelWidth);
  Set_Property(panel_class, cell, "Height", g_overlay_layout.bar_h);
  Widget_Append_Child(root, cell);
  return cell;
}

bool ensure_bg_panel(MonoObject *root) {
  if (!root)
    return false;

  const bool has_enabled_metric =
      g_settings.overlay_enabled && g_settings.overlay_background &&
      (g_settings.overlay_cpu || g_settings.all_cpu_usage ||
       g_settings.overlay_gpu || g_settings.overlay_ram ||
       g_settings.overlay_ip || g_settings.overlay_fps ||
       g_settings.overlay_fan);
  if (!has_enabled_metric)
    return false;

  MonoClass *widget_class =
      mono_class_from_name(pui_img, kUiNamespace, "Widget");
  if (!widget_class)
    return false;
  MonoObject *existing = Invoke<MonoObject *>(
      pui_img, widget_class, root, "FindWidgetByName",
      mono_string_new(Root_Domain, kBgPanelName));
  if (existing)
    return false;

  MonoClass *panel_class =
      mono_class_from_name(pui_img, kUiNamespace, "Panel");
  if (!panel_class)
    return false;

  MonoObject *panel = New_Object(panel_class);
  if (!panel)
    return false;
  mono_runtime_object_init(panel);

  Set_Property(panel_class, panel, "Name",
               mono_string_new(Root_Domain, kBgPanelName));
  Set_Property(panel_class, panel, "X", 0.0f);
  Set_Property(panel_class, panel, "Y", g_overlay_layout.bar_y);
  Set_Property(panel_class, panel, "Width", g_overlay_layout.bar_w);
  Set_Property(panel_class, panel, "Height", g_overlay_layout.bar_h);

  MonoObject *background = CreateUIColor(kBgR, kBgG, kBgB, kBgA);
  if (background)
    Set_Property_Invoke(panel_class, panel, "BackgroundColor", background);

  Widget_Append_Child(root, panel);
  return true;
}

}

void RemoveGameWidget(RemoveWidget widget) {
  auto remove_widgets = [](const std::vector<const char *> &widget_names) {
    MonoObject *root = find_root_widget();
    for (const char *name : widget_names) {
      if (std::strcmp(name, kBgPanelName) == 0)
        remove_named(root, name);
      else
        remove_metric_cell(root, name);
    }
  };

  switch (widget) {
  case REMOVE_GPU_OVERLAY:
    remove_widgets({"id_gpu_temp_value", "id_gpu_usage_value", "id_gpu_label",
                    "id_gpu_sep"});
    break;
  case REMOVE_CPU_OVERLAY:
    remove_widgets({"id_cpu_label", "id_cpu_temp_value", "id_cpu_usage_value",
                    "id_cpu_sep"});
    break;
  case REMOVE_RAM_OVERLAY:
    remove_widgets({"id_ram_label", "id_ram_value", "id_ram_sep"});
    break;
  case REMOVE_IP_OVERLAY:
    remove_widgets({"id_ip_label", "id_ip_value", "id_ip_sep"});
    break;
  case REMOVE_FAN_OVERLAY:
    remove_widgets({"id_fan_label", "id_fan_value", "id_fan_sep"});
    break;
  case REMOVE_FPS_OVERLAY:
    remove_widgets({"id_fps_label", "id_fps_value", "id_fps_sep"});
    break;
  case REMOVE_ALL_OVERLAYS:
    remove_widgets(kAllOverlayNames);
    break;
  }
}

bool CreateGameWidget(CreateWidget widget) {
  if (!g_settings.overlay_enabled)
    return true;
  X5Guard::Diag::Scope scope("Overlay");

  MonoObject *root = find_root_widget();
  float screen_w = 0.0f;
  float screen_h = 0.0f;
  if (!resolve_root_dimensions(root, &screen_w, &screen_h))
    return false;

  apply_overlay_layout(screen_w, screen_h);
  MonoClass *widget_class =
      mono_class_from_name(pui_img, kUiNamespace, "Widget");
  MonoClass *label_class = mono_class_from_name(pui_img, kUiNamespace, "Label");
  if (!widget_class || !label_class)
    return false;

  MonoObject *bar_font = CreateUIFont(
      aniketos::overlay_font_pt(g_settings.overlay_font_size), kFontStyleBold,
      kFontWeightBlack);
  if (!bar_font)
    return false;

  const bool bg_created = ensure_bg_panel(root);

  std::vector<WidgetConfig> configs;
  switch (widget) {
  case CREATE_GPU_OVERLAY:
    append_gpu(configs);
    break;
  case CREATE_CPU_OVERLAY:
    append_cpu(configs);
    break;
  case CREATE_RAM_OVERLAY:
    append_ram(configs);
    break;
  case CREATE_IP_OVERLAY:
    append_ip(configs);
    break;
  case CREATE_FAN_OVERLAY:
    append_fan(configs);
    break;
  case CREATE_FPS_OVERLAY:
    append_fps(configs);
    break;
  case CREATE_ALL_OVERLAYS:
    append_fps(configs);
    append_cpu(configs);
    append_gpu(configs);
    append_ram(configs);
    append_ip(configs);
    append_fan(configs);
    break;
  }

  std::vector<MonoObject *> created_cells;
  created_cells.reserve(configs.size());
  bool created_all = true;
  for (const auto &config : configs) {
    MonoObject *cell = create_metric_cell(root, config.id, config.x);
    if (!cell) {
      created_all = false;
      break;
    }
    created_cells.push_back(cell);
    MonoObject *label = CreateLabel(
        config.id, 0.0f, g_overlay_layout.label_margin_top, config.text,
        bar_font, config.bold, kVerticalAlignTop, config.r, config.g, config.b,
        config.a);
    if (!label) {
      created_all = false;
      break;
    }
    Set_Property(label_class, label, "Width", kInitialLabelWidth);
    Set_Property(label_class, label, "HorizontalAlignment",
                 kHorizontalAlignLeft);
    Set_Property(label_class, label, "VerticalAlignment", kVerticalAlignTop);
    Set_Property(label_class, label, "FitWidthToText", false);
    Set_Property(label_class, label, "FitHeightToText", true);
    Widget_Append_Child(cell, label);
  }
  if (!created_all) {
    for (MonoObject *cell : created_cells)
      Invoke<void>(pui_img, widget_class, cell, "RemoveFromParent");
    if (bg_created)
      remove_named(root, kBgPanelName);
    return false;
  }
  return true;
}
