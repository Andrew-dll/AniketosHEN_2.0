#include "aniketos_ui/menu_style.hpp"

#include <aniketos/settings.hpp>

#include <algorithm>
#include <cmath>

namespace AniketosUI {
namespace {

Color hsv(float hue, float saturation, float value, float alpha) {
  hue = std::isfinite(hue) ? std::fmod(hue, 360.0f) : 0.0f;
  if (hue < 0.0f)
    hue += 360.0f;
  const float chroma = value * saturation;
  const float part = hue / 60.0f;
  const float x = chroma * (1.0f - std::fabs(std::fmod(part, 2.0f) - 1.0f));
  float r = 0.0f;
  float g = 0.0f;
  float b = 0.0f;
  if (part < 1.0f) {
    r = chroma;
    g = x;
  } else if (part < 2.0f) {
    r = x;
    g = chroma;
  } else if (part < 3.0f) {
    g = chroma;
    b = x;
  } else if (part < 4.0f) {
    g = x;
    b = chroma;
  } else if (part < 5.0f) {
    r = x;
    b = chroma;
  } else {
    r = chroma;
    b = x;
  }
  const float m = value - chroma;
  return {r + m, g + m, b + m, alpha};
}

}

MenuStyle StyleFromShellSettings(const aniketos::Settings &settings) {
  MenuStyle style{};
  style.color_animation = settings.vsh_color_animation;
  style.color_animation_speed = settings.vsh_color_animation_speed;
  style.accent = {settings.vsh_right_r, settings.vsh_right_g,
                  settings.vsh_right_b, 1.0f};
  return style;
}

Color AnimatedColor(const MenuStyle &style, std::uint64_t frame_ms, float alpha) {
  Color base = style.accent;
  base.a = alpha;
  const int mode = std::clamp(style.color_animation, 0, 3);
  if (!mode)
    return base;
  const float speed = std::clamp(style.color_animation_speed, 25, 400) / 100.0f;
  const float phase = static_cast<float>(frame_ms % 120000u) * 0.001f * speed;
  switch (mode) {
  case 1:
    return hsv(phase * 70.0f, 1.0f, 1.0f, alpha);
  case 2: {
    const float pulse = 0.62f + 0.38f * (std::sin(phase * 3.0f) * 0.5f + 0.5f);
    return {base.r * pulse, base.g * pulse, base.b * pulse, alpha};
  }
  case 3:
    return hsv(188.0f + std::sin(phase * 1.8f) * 16.0f, 0.90f, 1.0f, alpha);
  default:
    return base;
  }
}

}
