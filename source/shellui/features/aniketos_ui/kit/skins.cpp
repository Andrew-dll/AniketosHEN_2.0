/* Kabuki kit skins. Ported and adapted from Kabuki
 * (https://github.com/stupiditytries/kabuki-ps5, src/ui/native_layout.hpp),
 * Copyright (C) stupiditytries, GPL-3.0-or-later. */
#include "aniketos_ui/kit/skins.hpp"

#include <algorithm>
#include <cmath>

namespace AniketosUI::Kit {
namespace {

struct VeilStop {
  float y;
  float alpha;
};

float veil_profile(float y) {
  static constexpr VeilStop stops[] = {
      {0, 0.94f},   {90, 0.94f},  {135, 0.87f}, {180, 0.81f},
      {225, 0.72f}, {270, 0.61f}, {315, 0.54f}, {360, 0.53f},
      {630, 0.53f}, {675, 0.57f}, {720, 0.64f}, {765, 0.71f},
      {810, 0.77f}, {855, 0.82f}, {900, 0.84f}, {1080, 0.80f}};
  constexpr int count = static_cast<int>(sizeof(stops) / sizeof(stops[0]));
  if (y <= stops[0].y)
    return stops[0].alpha;
  for (int i = 1; i < count; ++i) {
    if (y <= stops[i].y) {
      const VeilStop &from = stops[i - 1];
      const VeilStop &to = stops[i];
      return from.alpha +
             (to.alpha - from.alpha) * (y - from.y) / (to.y - from.y);
    }
  }
  return stops[count - 1].alpha;
}

float rounded_distance(float x, float y, float width, float height,
                       float radius) {
  const float limit = std::min(width, height) / 2.0f;
  const float r = std::clamp(radius, 0.0f, std::max(limit, 0.0f));
  const float qx = std::fabs(x - width / 2.0f) - (width / 2.0f - r);
  const float qy = std::fabs(y - height / 2.0f) - (height / 2.0f - r);
  const float ox = std::max(qx, 0.0f);
  const float oy = std::max(qy, 0.0f);
  return std::sqrt(ox * ox + oy * oy) + std::min(std::max(qx, qy), 0.0f) - r;
}

struct RingStop {
  float degrees;
  unsigned char r, g, b;
};

}

Rgb RingColour(float degrees) {
  static constexpr RingStop stops[] = {
      {0, 132, 134, 149},   {22, 110, 114, 123},  {44, 81, 89, 92},
      {66, 71, 75, 78},     {88, 73, 81, 84},     {110, 96, 101, 107},
      {132, 116, 120, 129}, {154, 133, 135, 148}, {176, 131, 134, 153},
      {198, 146, 142, 159}, {220, 158, 148, 159}, {242, 161, 147, 162},
      {264, 131, 134, 153}, {286, 131, 134, 149}, {330, 126, 129, 148},
      {352, 128, 134, 150}};
  constexpr int count = static_cast<int>(sizeof(stops) / sizeof(stops[0]));
  degrees = std::fmod(degrees, 360.0f);
  if (degrees < 0.0f)
    degrees += 360.0f;
  for (int i = 0; i < count; ++i) {
    const RingStop &from = stops[i];
    const RingStop &to = stops[(i + 1) % count];
    const float end = i + 1 < count ? to.degrees : to.degrees + 360.0f;
    if (degrees >= from.degrees && degrees <= end) {
      const float t = (degrees - from.degrees) / (end - from.degrees);
      return {(from.r + (to.r - from.r) * t) / 255.0f,
              (from.g + (to.g - from.g) * t) / 255.0f,
              (from.b + (to.b - from.b) * t) / 255.0f};
    }
  }
  return {stops[0].r / 255.0f, stops[0].g / 255.0f, stops[0].b / 255.0f};
}

void SkinSize(Skin kind, float w, float h, float px_per_unit, int &pw,
              int &ph) {
  float scale = px_per_unit;
  switch (kind) {
  case Skin::Veil:
    pw = 64;
    ph = 270;
    return;
  case Skin::Separator:
    pw = 64;
    ph = std::max(1, static_cast<int>(std::lround(h * scale)));
    return;
  case Skin::Card:
  case Skin::Shadow:
    scale = std::min(scale, 1.0f);
    break;
  default:
    break;
  }
  pw = std::max(1, static_cast<int>(std::lround(w * scale)));
  ph = std::max(1, static_cast<int>(std::lround(h * scale)));
}

std::vector<unsigned char> SkinPixels(Skin kind, float w, float h, float radius,
                                      int pw, int ph) {
  std::vector<unsigned char> pixels(
      static_cast<size_t>(std::max(pw, 0)) * std::max(ph, 0) * 4);
  if (pw <= 0 || ph <= 0 || w <= 0 || h <= 0)
    return pixels;
  const float sx = pw / w;
  const float sy = ph / h;
  for (int py = 0; py < ph; ++py) {
    for (int px = 0; px < pw; ++px) {
      float alpha = 1.0f;
      float red = 1.0f;
      float green = 1.0f;
      float blue = 1.0f;
      const float ux = (px + 0.5f) / sx;
      const float uy = (py + 0.5f) / sy;
      switch (kind) {
      case Skin::Veil:
        alpha = veil_profile((py + 0.5f) * 1080.0f / ph);
        red = 2.0f / 255.0f;
        green = 3.0f / 255.0f;
        blue = 10.0f / 255.0f;
        break;
      case Skin::Separator: {
        const float t = (px + 0.5f) / pw;
        alpha = Smooth(std::min(t, 1.0f - t) * 10.0f);
        break;
      }
      case Skin::Ring: {
        const float d = rounded_distance(ux, uy, w, h, radius);
        alpha = std::clamp((1.25f + 0.5f / sx - std::fabs(d + 1.75f)) * sx,
                           0.0f, 1.0f);
        float degrees =
            std::atan2(uy - h / 2.0f, ux - w / 2.0f) * 57.2957795f;
        if (degrees < 0.0f)
          degrees += 360.0f;
        const Rgb colour = RingColour(degrees);
        red = colour.r;
        green = colour.g;
        blue = colour.b;
        break;
      }
      case Skin::Outline: {
        const float d =
            rounded_distance(ux, uy, w, h, std::min(w, h) / 2.0f);
        alpha = std::clamp(std::min(-d, d + radius) * sx + 0.5f, 0.0f, 1.0f);
        break;
      }
      case Skin::CircleHole: {
        const float d = std::hypot(ux - w / 2.0f, uy - h / 2.0f);
        alpha = std::clamp((d - radius) * sx + 0.5f, 0.0f, 1.0f);
        break;
      }
      case Skin::CircleRing: {
        const float d = std::hypot(ux - w / 2.0f, uy - h / 2.0f);
        const float outer = std::min(w, h) / 2.0f;
        const float inner = outer - radius;
        alpha = std::clamp((outer - d) * sx + 0.5f, 0.0f, 1.0f) *
                std::clamp((d - inner) * sx + 0.5f, 0.0f, 1.0f);
        break;
      }
      case Skin::Shadow: {
        const float d = rounded_distance(ux - kShadowPad, uy - kShadowPad - 6.0f,
                                         w - 2.0f * kShadowPad,
                                         h - 2.0f * kShadowPad, radius);
        const float spread = std::max(d, 0.0f) / (kShadowPad * 0.42f);
        alpha = 0.55f * std::exp(-spread * spread);
        red = green = blue = 0.0f;
        break;
      }
      default: {
        const float rad = kind == Skin::Disc   ? std::min(w, h) / 2.0f
                          : kind == Skin::Pill ? h / 2.0f
                                               : radius;
        alpha = std::clamp(-rounded_distance(ux, uy, w, h, rad) * sx + 0.5f,
                           0.0f, 1.0f);
        if (kind == Skin::Corners)
          alpha = 1.0f - alpha;
        if (kind == Skin::Card) {
          const float t = std::clamp(
              std::sqrt(ux * ux + (h - uy) * (h - uy)) / 700.0f, 0.0f, 1.0f);
          red = (42.0f + (22.0f - 42.0f) * t) / 255.0f;
          green = (46.0f + (25.0f - 46.0f) * t) / 255.0f;
          blue = (49.0f + (30.0f - 49.0f) * t) / 255.0f;
        }
        break;
      }
      }
      unsigned char *pixel = &pixels[(static_cast<size_t>(py) * pw + px) * 4];
      pixel[0] = static_cast<unsigned char>(std::lround(red * 255.0f));
      pixel[1] = static_cast<unsigned char>(std::lround(green * 255.0f));
      pixel[2] = static_cast<unsigned char>(std::lround(blue * 255.0f));
      pixel[3] = static_cast<unsigned char>(
          std::lround(std::clamp(alpha, 0.0f, 1.0f) * 255.0f));
    }
  }
  return pixels;
}

uint64_t SkinKey(Skin kind, int pw, int ph, float radius) {
  const uint64_t r =
      static_cast<uint64_t>(std::lround(std::max(radius, 0.0f) * 16.0f)) &
      0xFFFF;
  return static_cast<uint64_t>(kind) << 56 |
         (static_cast<uint64_t>(pw) & 0xFFFFF) << 36 |
         (static_cast<uint64_t>(ph) & 0xFFFFF) << 16 | r;
}

}
