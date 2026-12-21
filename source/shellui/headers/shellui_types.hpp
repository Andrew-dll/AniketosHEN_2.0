/* Copyright (C) 2025 OnionHEN / LightningMods */
#pragma once

#include "defs.h"
#include "external_symbols.hpp"
#include "overlay_layout.hpp"

#include <aniketos/lnc.h>
#include <aniketos/payload_config.h>
#include <aniketos/settings.hpp>

#include <string>
#include <string_view>

inline constexpr int SCE_REGMGR_ENT_KEY_DEVENV_TOOL_SHELLUI_disp_titleid =
    2013448470;
inline constexpr int SCE_REGMGR_INT_SIZE = 4;
inline constexpr unsigned int SCE_REGMGR_ERROR_PRM_REGID = 0x800D0203u;

inline constexpr std::string_view base64_chars =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZ"
    "abcdefghijklmnopqrstuvwxyz"
    "0123456789+/";

enum RemoveWidget {
  REMOVE_GPU_OVERLAY,
  REMOVE_CPU_OVERLAY,
  REMOVE_RAM_OVERLAY,
  REMOVE_IP_OVERLAY,
  REMOVE_FAN_OVERLAY,
  REMOVE_FPS_OVERLAY,
  REMOVE_ALL_OVERLAYS,
};

enum CreateWidget {
  CREATE_GPU_OVERLAY,
  CREATE_CPU_OVERLAY,
  CREATE_RAM_OVERLAY,
  CREATE_IP_OVERLAY,
  CREATE_FAN_OVERLAY,
  CREATE_FPS_OVERLAY,
  CREATE_ALL_OVERLAYS,
};

struct WidgetConfig {
  const char *id;
  float x;
  float y;
  const char *text;
  int bold;
  float r;
  float g;
  float b;
  float a;
};

void RemoveGameWidget(RemoveWidget widget);
bool CreateGameWidget(CreateWidget widget);

struct LaunchAppParam {
  unsigned int size;
  int userId;
  int appAttr;
  int enableCrashReport;
  int checkFlag;
  unsigned long contextId;
  bool isSpeculativeLaunch;
};

struct PayloadEntry {
  std::string path;
  std::string shellui_path;
  std::string tid;
  std::string id;
  std::string name;
  std::string version;
  AniketosPayloadConfig config{};
};

enum Cheats_Shortcut {
  CHEATS_SC_OFF = 0,
  R3_L3,
  L2_TRIANGLE,
  LONG_OPTIONS,
  CHEATS_LONG_SHARE,
  CHEATS_SINGLE_SHARE,
};

enum Toolbox_Shortcut {
  TOOLBOX_SC_OFF = 0,
  L2_R3,
  TOOLBOX_LONG_SHARE,
  TOOLBOX_SINGLE_SHARE,
};

enum overlay_positions {
  OVERLAY_POS_TOP_LEFT = 0,
  OVERLAY_POS_TOP_RIGHT,
  OVERLAY_POS_BOTTOM_LEFT,
  OVERLAY_POS_BOTTOM_RIGHT
};

extern aniketos::Settings g_settings;

using OverlayLayout = aniketos::overlay::Layout;
extern OverlayLayout g_overlay_layout;
