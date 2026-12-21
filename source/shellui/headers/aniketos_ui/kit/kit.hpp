/* Ported and adapted from Kabuki (https://github.com/stupiditytries/kabuki-ps5,
 * src/ui/native_layout.hpp), Copyright (C) stupiditytries, GPL-3.0-or-later.
 */
#pragma once

#include <algorithm>
#include <cmath>
#include <string>

namespace AniketosUI::Kit {

struct Rgb {
  float r, g, b;
};

struct Box {
  float x, y, w, h;
};

using Widget = int;
constexpr Widget kScreen = 0;
constexpr Widget kNone = -1;

enum Weight {
  kNormal = 0,
  kBold = 1,
  kLight = 2,
  kMedium = 3,
  kUi3Light = 4,
  kUi3Bold = 5,
  kUi3Medium = 6
};

enum Align {
  kLeft = 0,
  kCentre = 1,
  kRight = 2
};

enum Trim {
  kEllipsis = 3,
  kMarquee = 6
};

enum class Skin {
  Card,
  Shadow,
  Rounded,
  Disc,
  Ring,
  Pill,
  Separator,
  Veil,
  Corners,
  Outline,
  CircleHole,
  CircleRing
};

enum class Sound {
  FocusMove,
  Decide,
  Cancel,
  OpenPanel,
  ClosePanel,
  OpenOption,
  CloseOption,
  SwitchOn,
  SwitchOff,
  Slider
};

struct TextStyle {
  float size = 24;
  int weight = kNormal;
  Rgb colour{1, 1, 1};
  int align = kLeft;
  int trim = kEllipsis;
};

struct FocusSpot {
  int id = -1;
  Box box{};
  float radius = 0;
};

constexpr Rgb kWhite{1, 1, 1};
constexpr Rgb kHeaderInk{200 / 255.f, 201 / 255.f, 205 / 255.f};
constexpr Rgb kSecondary{206 / 255.f, 207 / 255.f, 211 / 255.f};
constexpr Rgb kDarkInk{21 / 255.f, 22 / 255.f, 26 / 255.f};
constexpr Rgb kBarFill{183 / 255.f, 184 / 255.f, 188 / 255.f};
constexpr Rgb kPopupFace{44 / 255.f, 48 / 255.f, 53 / 255.f};
constexpr float kFocusFill = 34 / 255.f;
constexpr float kShadowPad = 24;

inline Box TextBox(float x, float baseline, float w, float size) {
  return {x, baseline - 1.03f * size, w, 1.6f * size};
}

inline float EaseOut(float t) {
  t = std::clamp(t, 0.0f, 1.0f);
  return 1.0f - (1.0f - t) * (1.0f - t) * (1.0f - t);
}

inline float Smooth(float t) {
  t = std::clamp(t, 0.0f, 1.0f);
  return t * t * (3.0f - 2.0f * t);
}

inline float Approach(float value, float target, float dt, float tau,
                      float snap = 0.002f) {
  if (value < -9000)
    return target;
  const float next = value + (target - value) * (1 - std::exp(-dt / tau));
  return std::fabs(next - target) < snap ? target : next;
}

inline std::string Icon(const char *name) {
  return std::string("cxml://ui3/") + name;
}

inline float TextWidth(const std::string &text, float size, int weight) {
  const bool is_bold = weight == kBold || weight == kUi3Bold;
  const bool is_light = weight == kLight || weight == kUi3Light;
  float advance = 0;
  for (const char character : text) {
    const unsigned char c = static_cast<unsigned char>(character);
    if (c >= 0x80) {
      if (c >= 0xC0)
        advance += c >= 0xE0 ? 1.0f : 0.6f;
      continue;
    }
    if (c == ' ')
      advance += 0.25f;
    else if (c == 'i' || c == 'l' || c == 'j' || c == '.' || c == ',' ||
             c == ':' || c == ';' || c == '|' || c == '!' || c == '\'')
      advance += 0.24f;
    else if (c == 'm' || c == 'w' || c == 'M' || c == 'W' || c == '%')
      advance += 0.86f;
    else if (c >= 'A' && c <= 'Z')
      advance += 0.66f;
    else if (c >= '0' && c <= '9')
      advance += 0.56f;
    else if (c == 'f' || c == 't' || c == 'r')
      advance += 0.34f;
    else
      advance += 0.52f;
  }
  return advance * size * (is_bold ? 1.06f : is_light ? 0.97f : 1.0f);
}

class Backend {
public:
  virtual ~Backend() = default;

  virtual Widget Panel(Widget parent, Box box, bool clip) = 0;
  virtual Widget SkinBox(Widget parent, Box box, Skin kind, float radius) = 0;
  virtual Widget Image(Widget parent, Box box, const std::string &uri) = 0;
  virtual Widget Label(Widget parent, Box box, const TextStyle &style,
                       const std::string &text) = 0;

  virtual void Geometry(Widget widget, Box box) = 0;
  virtual void Show(Widget widget, bool visible) = 0;
  virtual void Alpha(Widget widget, float alpha) = 0;
  virtual void Text(Widget widget, const std::string &text) = 0;
  virtual void Tint(Widget widget, Rgb colour, float alpha) = 0;
  virtual void Picture(Widget widget, const std::string &uri) = 0;
  virtual void Cover(Widget) {}
  virtual bool Focus(const FocusSpot &spot, int presses) = 0;
  virtual void Play(Sound sound) = 0;
  virtual bool Ok() const = 0;
  virtual void Scale(Widget, float) {}
  virtual void SetTrim(Widget, int) {}
};

}
