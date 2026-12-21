#pragma once

#include <cstdint>

namespace AniketosTheme {

struct RGB {
  float r = 0.0f;
  float g = 0.0f;
  float b = 0.0f;
};

struct HSV {
  float h = 0.0f;
  float s = 0.0f;
  float v = 0.0f;
};

RGB ClampRGB(RGB color);
uint32_t RGBBytes(RGB color);
HSV RGBToHSV(RGB color);
RGB HSVToRGB(HSV color);
RGB TintPreservingBrightness(RGB source, RGB theme, float strength);

}
