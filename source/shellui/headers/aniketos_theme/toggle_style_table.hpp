#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace AniketosTheme::ToggleStyles {

struct Look {
  float x, y, w, h;
  uint32_t fill;
  uint32_t border;
};

struct Key {
  float at;
  float dx;
};

struct Piece {
  Look off, on;
  float border_width = 0.0f;
  float seconds = 0.2f;
  float delay = 0.0f;
  float curve[4] = {0.25f, 0.1f, 0.25f, 1.0f};
  float color_seconds = -1.0f;
  float color_delay = 0.0f;
  std::vector<Key> path;
  float path_seconds = 0.0f;
  bool dip = false;
  bool snap_off = false;
};

struct Style {
  const char *name;
  float width, height;
  std::vector<Piece> pieces;
  bool clip = false;
};

inline constexpr float kEase[4] = {0.25f, 0.1f, 0.25f, 1.0f};
inline constexpr float kEaseIn[4] = {0.42f, 0.0f, 1.0f, 1.0f};
inline constexpr float kEaseOut[4] = {0.0f, 0.0f, 0.58f, 1.0f};
inline constexpr float kEaseInOut[4] = {0.42f, 0.0f, 0.58f, 1.0f};

inline Piece piece(Look off, Look on, float seconds, const float curve[4],
                   float border_width = 0.0f) {
  Piece result;
  result.off = off;
  result.on = on;
  result.seconds = seconds;
  std::copy_n(curve, 4, result.curve);
  result.border_width = border_width;
  return result;
}

namespace detail {

inline Style IndicatorStyle() {
  Style style{"Indicator", 115.0f, 55.0f, {}};
  style.pieces.push_back(piece({0, 0, 115, 55, 0xff252532, 0xff32303e},
                               {0, 0, 115, 55, 0xff252532, 0xff32303e},
                               0.0f, kEase, 1.0f));
  Piece ring = piece({73.0f, 15, 25, 25, 0x00000000, 0xffef565f},
                     {14.3f, 15, 25, 25, 0x00000000, 0xff60d480}, 1.0f,
                     kEase, 3.0f);
  ring.dip = true;
  ring.snap_off = true;
  style.pieces.push_back(ring);
  style.pieces.push_back(piece({7.0f, 6.5f, 42, 42, 0xff313040, 0xff424151},
                               {65.6f, 6.5f, 42, 42, 0xff313040, 0xff424151},
                               0.3f, kEaseIn, 1.0f));
  return style;
}

inline Style ClassicStyle() {
  Style style{"Classic", 51.0f, 31.0f, {}};
  style.pieces.push_back(piece({0, 0, 51, 31, 0xffe9e9eb, 0},
                               {0, 0, 51, 31, 0xff34c759, 0}, 0.2f,
                               kEaseOut));
  style.pieces.push_back(piece({2, 2, 27, 27, 0xffffffff, 0},
                               {22, 2, 27, 27, 0xffffffff, 0}, 0.2f,
                               kEaseOut));
  return style;
}

inline Style MetalStyle() {
  Style style{"Metal", 20.0f, 10.0f, {}};
  style.pieces.push_back(piece({0, 0, 20, 10, 0xffd5d5d5, 0xffb0b0b0},
                               {0, 0, 20, 10, 0xffd5d5d5, 0xffb0b0b0},
                               0.0f, kEase, 0.1f));
  style.pieces.push_back(piece({2.5f, 2.5f, 5, 5, 0xff1b7fcf, 0},
                               {2.5f, 2.5f, 5, 5, 0xff1b7fcf, 0}, 0.0f,
                               kEase));
  style.pieces.push_back(piece({12.5f, 2.5f, 5, 5, 0xffa8a8a8, 0},
                               {12.5f, 2.5f, 5, 5, 0xffa8a8a8, 0}, 0.0f,
                               kEase));
  style.pieces.push_back(piece({7.5f, 4.75f, 5, 0.5f, 0xffaaaaaa, 0},
                               {7.5f, 4.75f, 5, 0.5f, 0xffaaaaaa, 0},
                               0.0f, kEase));
  style.pieces.push_back(piece({7.5f, 4.75f, 2.25f, 0.5f, 0xff2196f3, 0},
                               {7.5f, 4.75f, 3.25f, 0.5f, 0xff2196f3, 0},
                               0.5f, kEase));
  style.pieces.push_back(
      piece({0.333f, 0.25f, 9.375f, 9.375f, 0xffd9d9d9, 0xff8a8a8a},
            {10.292f, 0.25f, 9.375f, 9.375f, 0xffd9d9d9, 0xff2196f3},
            0.5f, kEase, 0.45f));
  return style;
}

inline Style SkullStyle() {
  Style style{"Skull", 20.0f, 10.0f, {}};
  style.clip = true;
  style.pieces.push_back(piece({0, 0, 20, 10, 0xff141414, 0xff000000},
                               {0, 0, 20, 10, 0xff141414, 0xff000000},
                               0.0f, kEase, 0.1f));
  std::vector<Key> reach = {{0.0f, 13.0f}, {0.25f, 0.0f}, {0.33f, 0.0f},
                            {0.66f, 10.0f}, {0.80f, 10.0f}, {1.0f, 13.0f}};
  for (Key &key : reach)
    key.dx -= 13.0f;
  const auto bone = [&](float x, float y, float w, float h) {
    const Look look{x + 13.0f, y, w, h, 0xffffffff, 0};
    Piece part = piece(look, look, 0.0f, kEase);
    part.path = reach;
    part.path_seconds = 1.5f;
    style.pieces.push_back(part);
  };
  bone(12.0f, 4.5f, 5.25f, 0.425f);
  bone(12.0f, 5.075f, 5.25f, 0.425f);
  bone(8.9f, 3.95f, 2.9f, 0.4f);
  bone(8.7f, 4.5f, 3.1f, 0.4f);
  bone(8.7f, 5.1f, 3.1f, 0.4f);
  bone(8.9f, 5.65f, 2.9f, 0.4f);
  const auto skull = [&](float x, float y, float w, float h, uint32_t dim,
                         uint32_t lit) {
    Piece part = piece({0.6f + x, 0.6f + y, w, h, dim, 0},
                       {10.667f + x, 0.6f + y, w, h, lit, 0}, 0.5f,
                       kEaseInOut);
    part.delay = 0.5f;
    part.color_delay = 0.75f;
    part.color_seconds = 0.01f;
    style.pieces.push_back(part);
  };
  skull(0.0f, 0.0f, 8.75f, 7.0f, 0xff888888, 0xffffffff);
  skull(1.3f, 3.95f, 1.75f, 1.75f, 0xff141414, 0xff141414);
  skull(5.7f, 3.95f, 1.75f, 1.75f, 0xff141414, 0xff141414);
  skull(2.6f, 6.6f, 3.55f, 1.7f, 0xff888888, 0xffffffff);
  return style;
}

inline Style IndicatorLightStyle() {
  Style style{"Indicator Light", 115.0f, 55.0f, {}};
  style.pieces.push_back(piece({0, 0, 115, 55, 0xfff9fafb, 0x1a000000},
                               {0, 0, 115, 55, 0xfff9fafb, 0x1a000000},
                               0.0f, kEase, 1.0f));
  Piece ring = piece({74.0f, 15.5f, 24, 24, 0xe6ffffff, 0xffff5b61},
                     {15.3f, 15.5f, 24, 24, 0xe6ffffff, 0xff35c759}, 0.9f,
                     kEase, 3.0f);
  ring.dip = true;
  ring.snap_off = true;
  style.pieces.push_back(ring);
  style.pieces.push_back(piece({7.0f, 6.5f, 42, 42, 0xfff2f3f5, 0x14000000},
                               {65.6f, 6.5f, 42, 42, 0xfff2f3f5, 0x14000000},
                               0.28f, kEaseInOut, 1.0f));
  return style;
}

}

inline const std::vector<Style> &styles() {
  static const std::vector<Style> all = {
      detail::IndicatorStyle(), detail::ClassicStyle(), detail::MetalStyle(),
      detail::SkullStyle(), detail::IndicatorLightStyle()};
  return all;
}

inline float timing(const float curve[4], float x) {
  if (x <= 0.0f)
    return 0.0f;
  if (x >= 1.0f)
    return 1.0f;
  const auto bezier = [](float t, float p1, float p2) {
    const float u = 1.0f - t;
    return 3.0f * u * u * t * p1 + 3.0f * u * t * t * p2 + t * t * t;
  };
  float low = 0.0f;
  float high = 1.0f;
  float t = x;
  for (int i = 0; i < 18; ++i) {
    t = (low + high) * 0.5f;
    if (bezier(t, curve[0], curve[2]) < x)
      low = t;
    else
      high = t;
  }
  return bezier(t, curve[1], curve[3]);
}

inline float excursion(const Piece &part, float elapsed) {
  if (part.path.size() < 2 || part.path_seconds <= 0.0f)
    return 0.0f;
  const float at = std::clamp(elapsed / part.path_seconds, 0.0f, 1.0f);
  for (std::size_t i = 1; i < part.path.size(); ++i) {
    const Key &from = part.path[i - 1];
    const Key &to = part.path[i];
    if (at > to.at && i + 1 < part.path.size())
      continue;
    const float span = to.at - from.at;
    const float local =
        span > 0.0f ? std::clamp((at - from.at) / span, 0.0f, 1.0f) : 1.0f;
    return from.dx + (to.dx - from.dx) * timing(kEaseInOut, local);
  }
  return part.path.back().dx;
}

inline float longest(const Style &style) {
  float seconds = 0.0f;
  for (const Piece &part : style.pieces) {
    const float move = part.delay + part.seconds;
    const float tint = part.color_seconds >= 0.0f
                           ? part.color_delay + part.color_seconds
                           : 0.0f;
    seconds = std::max({seconds, move, tint, part.path_seconds});
  }
  return seconds;
}

inline constexpr float kSwitchWidth = 64.0f, kSwitchHeight = 32.0f;

inline const Style *StyleAt(int style) {
  const std::vector<Style> &all = styles();
  return style >= 1 && style <= static_cast<int>(all.size())
             ? &all[static_cast<size_t>(style - 1)]
             : nullptr;
}

struct Shape {
  float x = 0.0f, y = 0.0f, w = 0.0f, h = 0.0f, radius = 0.0f;
  float fill[4] = {0.0f, 0.0f, 0.0f, 0.0f};
  float border[4] = {0.0f, 0.0f, 0.0f, 0.0f};
  float border_width = 0.0f;
  float opacity = 1.0f;
};

inline void MixArgb(uint32_t from, uint32_t to, float t, float out[4]) {
  const auto unpack = [](uint32_t color, float rgba[4]) {
    rgba[0] = static_cast<float>((color >> 16) & 0xff) / 255.0f;
    rgba[1] = static_cast<float>((color >> 8) & 0xff) / 255.0f;
    rgba[2] = static_cast<float>(color & 0xff) / 255.0f;
    rgba[3] = static_cast<float>((color >> 24) & 0xff) / 255.0f;
  };
  float from_rgba[4];
  float to_rgba[4];
  unpack(from, from_rgba);
  unpack(to, to_rgba);
  const float amount = std::clamp(t, 0.0f, 1.0f);
  const float *from_hue = from_rgba[3] > 0.0f ? from_rgba : to_rgba;
  const float *to_hue = to_rgba[3] > 0.0f ? to_rgba : from_rgba;
  for (int i = 0; i < 3; ++i)
    out[i] = from_hue[i] + (to_hue[i] - from_hue[i]) * amount;
  out[3] = from_rgba[3] + (to_rgba[3] - from_rgba[3]) * amount;
}

inline Shape ShapeOf(const Style &style, const Piece &part, bool on,
                     float elapsed, bool settled) {
  float progress = 1.0f;
  float tint = 1.0f;
  float opacity = 1.0f;
  float shift = 0.0f;
  if (!settled && !(part.snap_off && !on)) {
    const float linear =
        part.seconds > 0.0f
            ? std::clamp((elapsed - part.delay) / part.seconds, 0.0f, 1.0f)
            : 1.0f;
    progress = timing(part.curve, linear);
    if (part.color_seconds >= 0.0f) {
      const float color_progress =
          part.color_seconds > 0.0f
              ? std::clamp((elapsed - part.color_delay) / part.color_seconds,
                           0.0f, 1.0f)
              : (elapsed >= part.color_delay ? 1.0f : 0.0f);
      tint = timing(kEase, color_progress);
    } else {
      tint = std::clamp(progress, 0.0f, 1.0f);
    }
    if (part.dip && on)
      opacity = linear < 0.3f ? 1.0f - timing(kEase, linear / 0.3f)
                              : timing(kEase, (linear - 0.3f) / 0.7f);
    shift = excursion(part, elapsed);
  }
  const Look &from = on ? part.off : part.on;
  const Look &to = on ? part.on : part.off;
  const auto lerp = [progress](float a, float b) {
    return a + (b - a) * progress;
  };
  const float scale =
      std::min(kSwitchWidth / style.width, kSwitchHeight / style.height);
  const float left = kSwitchWidth - style.width * scale;
  const float top = (kSwitchHeight - style.height * scale) * 0.5f;
  Shape shape;
  shape.w = std::max(0.0f, lerp(from.w, to.w)) * scale;
  shape.h = std::max(0.0f, lerp(from.h, to.h)) * scale;
  shape.x = left + (lerp(from.x, to.x) + shift) * scale;
  shape.y = top + lerp(from.y, to.y) * scale;
  shape.radius = std::min(shape.w, shape.h) * 0.5f;
  MixArgb(from.fill, to.fill, tint, shape.fill);
  if (part.border_width > 0.0f) {
    shape.border_width = std::max(1.0f, part.border_width * scale);
    MixArgb(from.border, to.border, tint, shape.border);
  }
  shape.opacity = opacity;
  return shape;
}

}

