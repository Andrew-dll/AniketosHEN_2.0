/* Copyright (C) 2026 AniketosHEN contributors */

#include "aniketos_theme/global_theme.hpp"
#include "aniketos_theme/customization.hpp"

#include <aniketos/settings.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace AniketosTheme::GlobalTheme {
namespace {

float clamp_unit(float value) { return std::clamp(value, 0.0f, 1.0f); }

float phase_seconds(uint64_t monotonic_ms) {
  const uint64_t quantized_ms = monotonic_ms - monotonic_ms % 16u;
  const float speed =
      std::clamp(g_settings.vsh_color_animation_speed, 25, 400) / 100.0f;
  return static_cast<float>(quantized_ms % 120000u) * 0.001f * speed;
}

}

bool Active() { return CustomizationOn() && g_settings.vsh_global_theme_enabled; }

bool Animated() {
  return Active() && std::clamp(g_settings.vsh_color_animation, 0, 3) != 0;
}

bool OwnsLook() { return Active(); }

bool LookAnimated() { return Animated(); }

RGB Color(uint64_t monotonic_ms) {
  const RGB base{clamp_unit(g_settings.vsh_left_r),
                 clamp_unit(g_settings.vsh_left_g),
                 clamp_unit(g_settings.vsh_left_b)};
  if (!Active())
    return base;

  const float phase = phase_seconds(monotonic_ms);
  switch (std::clamp(g_settings.vsh_color_animation, 0, 3)) {
  case 1:
    return HSVToRGB({phase * 70.0f, 1.0f, 1.0f});
  case 2: {
    const float brightness =
        0.62f + 0.38f * (std::sin(phase * 3.0f) * 0.5f + 0.5f);
    return {base.r * brightness, base.g * brightness,
            base.b * brightness};
  }
  case 3:
    return HSVToRGB(
        {188.0f + std::sin(phase * 1.8f) * 16.0f, 0.90f, 1.0f});
  default:
    return base;
  }
}

}
