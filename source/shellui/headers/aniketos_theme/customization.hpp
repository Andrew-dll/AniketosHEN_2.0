#pragma once

#include <algorithm>

#include <aniketos/settings.hpp>

extern aniketos::Settings g_settings;

namespace AniketosTheme {

inline bool CustomizationOn() { return g_settings.shell_customization_enabled; }

inline int TileRoundingPercent() {
  if (!CustomizationOn() || !g_settings.shell_tiles_circular)
    return -1;
  return std::clamp(g_settings.shell_tiles_corner_radius, 0, 100);
}

}
