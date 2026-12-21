#pragma once

#include <cstdint>

namespace aniketos { struct Settings; }

namespace AniketosUI {

struct Color {
  float r = 1.0f;
  float g = 1.0f;
  float b = 1.0f;
  float a = 1.0f;
};

struct MenuStyle {
  int color_animation = 0;
  int color_animation_speed = 100;
  Color accent{0.588f, 0.275f, 1.0f, 1.0f};
};

MenuStyle StyleFromShellSettings(const aniketos::Settings &settings);

Color AnimatedColor(const MenuStyle &style, std::uint64_t frame_ms, float alpha = 1.0f);

}
