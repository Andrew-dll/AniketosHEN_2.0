/* Layout and motion follow Kabuki (https://github.com/stupiditytries/kabuki-ps5,
 * src/ui/native_layout.hpp), Copyright (C) stupiditytries, GPL-3.0-or-later.
 */
#pragma once

#include "aniketos_shell/home/home_particles.hpp"
#include "aniketos_shell/home/particle_sim.hpp"
#include "aniketos_theme/toggle_style_table.hpp"
#include "aniketos_theme/toggle_styles.hpp"
#include "aniketos_ui/kit/kit.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <vector>

namespace AniketosShell::ShellMenu::Sweety {
namespace K = AniketosUI::Kit;

enum class RowKind {
  Page,
  Toggle,
  Slider,
  Choice,
  Shortcut,
  Action,
  Reading,
  Colour,
  Separator
};
struct Row {
  RowKind kind = RowKind::Action;
  std::string title, value;
  std::string icon;
  bool on = false;
  float fraction = -1;
  K::Rgb swatch{1, 1, 1};
  bool tint_icon = false;
  K::Rgb icon_color{1, 1, 1};
};
enum Group { kPages, kSettings, kActions, kReadings, kShortcuts, kGroups };

enum class PreviewKind { None, File, Clock, Tile, Profile, Qr, System };
struct Media {
  PreviewKind kind = PreviewKind::None;
  std::string name;
  std::string picture;
  std::string icon;
  std::string detail;
  bool pinned = false;
  bool clock_on = true;
  bool clock_date = true;
  std::string clock_time;
  std::string clock_date_text;
  K::Rgb clock_time_color{1, 1, 1};
  K::Rgb clock_date_color{1, 1, 1};
  int clock_time_size = 31;
  int clock_date_size = 17;
  int clock_date_gap = -2;
  int tile_shape = 0;
  int tile_rounding = 100;
  std::string tile_icon;
  std::string avatar;
  int presence = 0;
  bool qr_on = true;
};

struct View {
  std::string title, icon;
  uint32_t page = 0;
  int depth = 0;
  std::vector<Row> rows;
  int focus = -1;
  std::vector<std::string> rail;
  int rail_at = -1;
  int rail_side = 0;
  bool rail_horizontal = false;
  float rail_x = 1700, rail_y = 540;
  bool rail_focused = false;
  std::string sections[kGroups];
  std::string big_qr, big_qr_title;
  std::string big_info_title;
  std::string big_info_head[2], big_info_text[2];
  K::Rgb accent{0.25f, 0.55f, 1.0f};
  float x = 960, y = 540;
  int presses = 0;
  Media media;
};

struct Look {
  bool light = false;
  float scale = 1, width = 450;
  float text = 1;
  int weight = K::kNormal;
  int font = 0;
  int toggle = 0;
  float opacity = 1.0f;
  float rail_curve = 0.0f;
  float rail_size = 1.0f;
  bool particles = false;
  int particle_count = 24;
  float particle_speed = 1.0f;
  int particle_style = 0;
};
inline bool SameLook(const Look &a, const Look &b) {
  return a.light == b.light && std::fabs(a.scale - b.scale) < 0.001f &&
         std::fabs(a.width - b.width) < 0.5f &&
         std::fabs(a.text - b.text) < 0.001f && a.weight == b.weight &&
         a.font == b.font && a.toggle == b.toggle &&
         std::fabs(a.opacity - b.opacity) < 0.001f &&
         std::fabs(a.rail_curve - b.rail_curve) < 0.001f &&
         std::fabs(a.rail_size - b.rail_size) < 0.001f &&
         a.particles == b.particles && a.particle_count == b.particle_count &&
         std::fabs(a.particle_speed - b.particle_speed) < 0.001f &&
         a.particle_style == b.particle_style;
}

inline std::string MiddleEllipsis(const std::string &text, float width,
                                  float size, int weight) {
  const size_t n = text.size(), cut = text.rfind('/');
  if (cut == std::string::npos || K::TextWidth(text, size, weight) <= width)
    return text;
  const std::string dots = "\xE2\x80\xA6";
  auto next = [&](size_t i) {
    do
      ++i;
    while (i < n && (static_cast<unsigned char>(text[i]) & 0xC0) == 0x80);
    return i;
  };
  auto fits = [&](size_t head, size_t tail) {
    return K::TextWidth(text.substr(0, head) + dots + text.substr(tail), size,
                        weight) <= width;
  };
  size_t tail = cut;
  while (tail < n && !fits(0, tail))
    tail = next(tail);
  size_t head = 0;
  for (size_t more = next(head); more < tail && fits(more, tail); more = next(more))
    head = more;
  return text.substr(0, head) + dots + text.substr(tail);
}

inline std::vector<std::string> WrapLines(const std::string &text, float width,
                                          float size, int weight, int most) {
  std::vector<std::string> lines;
  std::string rest = text;
  while (static_cast<int>(lines.size()) + 1 < most &&
         K::TextWidth(rest, size, weight) > width) {
    size_t cut = std::string::npos;
    for (size_t at = rest.find_first_of(" /", 1); at != std::string::npos;
         at = rest.find_first_of(" /", at + 1)) {
      if (cut != std::string::npos &&
          K::TextWidth(rest.substr(0, at), size, weight) > width)
        break;
      cut = at;
    }
    if (cut == std::string::npos)
      break;
    lines.push_back(rest.substr(0, cut));
    const size_t next = rest[cut] == '/' ? cut : rest.find_first_not_of(' ', cut);
    rest = next == std::string::npos ? std::string() : rest.substr(next);
  }
  if (!rest.empty() || lines.empty())
    lines.push_back(rest);
  return lines;
}

inline Group GroupOf(RowKind kind) {
  switch (kind) {
  case RowKind::Page: return kPages;
  case RowKind::Shortcut: return kShortcuts;
  case RowKind::Action: return kActions;
  case RowKind::Reading: return kReadings;
  default: return kSettings;
  }
}

inline std::vector<int> Headings(const std::vector<Row> &rows) {
  const size_t n = rows.size();
  std::vector<int> group(n), heading(n, -1);
  int sections = 0;
  for (size_t i = 0; i < n; ++i) {
    int g = GroupOf(rows[i].kind);
    if (i > 0 && g != group[i - 1]) {
      size_t end = i;
      while (end < n && GroupOf(rows[end].kind) == g)
        ++end;
      if (end - i == 1)
        g = group[i - 1];
    }
    group[i] = g;
    if (i == 0 || g != group[i - 1]) {
      heading[i] = g;
      ++sections;
    }
  }
  bool settings = false;
  for (size_t i = 0; i < n; ++i) {
    if (GroupOf(rows[i].kind) != kSettings)
      continue;
    if (!settings && heading[i] < 0)
      heading[i] = kSettings;
    settings = true;
  }
  if (sections < 2 && !settings)
    std::fill(heading.begin(), heading.end(), -1);
  return heading;
}

inline float ReadingShare(const std::string &text) {
  const char *start = text.c_str();
  char *end = nullptr;
  const float a = std::strtof(start, &end);
  if (end == start)
    return -1;
  std::string rest(end);
  rest.erase(0, rest.find_first_not_of(' '));
  if (rest == "%")
    return std::clamp(a / 100.0f, 0.0f, 1.0f);
  if (rest.compare(0, 1, "/") != 0)
    return -1;
  const char *second = rest.c_str() + 1;
  const float b = std::strtof(second, &end);
  return end != second && b > 0 ? std::clamp(a / b, 0.0f, 1.0f) : -1;
}

class MediaPane {
  static constexpr float kW = 360, kPad = 16, kPicW = kW - 2 * kPad,
                         kPicH = kPicW * 9 / 16, kGap = 20, kIcon = 72,
                         kTile = 180, kAvatar = 200, kAvatarZoom = 250;
  float s_ = 1, a_ = 0, y_ = -9999;
  bool light_ = false;
  K::Rgb ink_{1, 1, 1}, secondary_{0.8f, 0.8f, 0.8f},
      face_rgb_{22 / 255.f, 25 / 255.f, 30 / 255.f};
  K::Widget shadow_ = K::kNone, card_ = K::kNone, face_ = K::kNone,
            profile_face_ = K::kNone, well_ = K::kNone, icon_ = K::kNone,
            picture_ = K::kNone, corners_ = K::kNone, name_ = K::kNone,
            detail_ = K::kNone, center_ = K::kNone, tile_icon_ = K::kNone,
            tile_name_ = K::kNone, tile_sub_ = K::kNone, tile_sub2_ = K::kNone,
            avatar_back_ = K::kNone, avatar_ring_ = K::kNone,
            avatar_pic_ = K::kNone, avatar_mask_ = K::kNone,
            avatar_icon_ = K::kNone, avatar_dot_ring_ = K::kNone,
            avatar_dot_ = K::kNone, frame_glow_ = K::kNone, frame_ = K::kNone;
  std::array<K::Widget, 21> tiles_{};
  std::array<K::Widget, 21> tile_masks_{};
  std::array<K::Widget, 33> clock_time_{};
  std::array<K::Widget, 19> clock_date_{};
  Media shown_{};
  std::string want_;
  uint64_t want_at_ = 0;
  std::string want_avatar_;
  uint64_t want_avatar_at_ = 0;
  std::string loaded_avatar_;
  float qr_p_ = 0;
  bool was_on_ = false;
  PreviewKind frame_kind_ = PreviewKind::None;
  uint64_t frame_at_ = 0;
  K::Box sc(float x, float y, float w, float h) const {
    return {x * s_, y * s_, w * s_, h * s_};
  }
  K::Box text(float x, float baseline, float w, float size) const {
    return K::TextBox(x * s_, baseline * s_, w * s_, size * s_);
  }
  static float card_height(PreviewKind kind) {
    switch (kind) {
    case PreviewKind::Clock: return kPad + kPicH + 48;
    case PreviewKind::Tile: return 294;
    case PreviewKind::Profile: return 336;
    case PreviewKind::Qr: return 376;
    case PreviewKind::System: return 260;
    case PreviewKind::File:
    case PreviewKind::None:
      break;
    }
    return kPad + kPicH + 80;
  }
  static K::Rgb presence_color(int presence) {
    switch (presence) {
    case 1: return {0.16f, 0.80f, 0.36f};
    case 2: return {0.94f, 0.27f, 0.27f};
    case 3: return {0.55f, 0.57f, 0.62f};
    default: return {0, 0, 0};
    }
  }
  K::Widget time_label(K::Backend &b, int size) {
    const int index = std::clamp(size, 24, 56) - 24;
    if (clock_time_[index] == K::kNone)
      clock_time_[index] =
          b.Label(card_, K::TextBox(0, 0, 1, 1),
                  {size * s_, K::kNormal, K::kWhite, K::kCentre, K::kEllipsis},
                  "");
    return clock_time_[index];
  }
  K::Widget date_label(K::Backend &b, int size) {
    const int index = std::clamp(size, 10, 28) - 10;
    if (clock_date_[index] == K::kNone)
      clock_date_[index] =
          b.Label(card_, K::TextBox(0, 0, 1, 1),
                  {size * s_, K::kLight, K::kWhite, K::kCentre, K::kEllipsis},
                  "");
    return clock_date_[index];
  }

public:
  void Create(K::Backend &b, K::Widget root, float s, bool light, K::Rgb ink,
              K::Rgb secondary) {
    *this = MediaPane{};
    s_ = s;
    light_ = light;
    ink_ = ink;
    secondary_ = secondary;
    for (K::Widget &w : tiles_)
      w = K::kNone;
    for (K::Widget &w : tile_masks_)
      w = K::kNone;
    for (K::Widget &w : clock_time_)
      w = K::kNone;
    for (K::Widget &w : clock_date_)
      w = K::kNone;
    const K::Rgb face = light ? K::Rgb{246 / 255.f, 247 / 255.f, 249 / 255.f}
                              : K::Rgb{22 / 255.f, 25 / 255.f, 30 / 255.f};
    face_rgb_ = face;
    shadow_ = b.SkinBox(root, sc(0, 0, kW + 2 * K::kShadowPad,
                                 card_height(PreviewKind::File) + 2 * K::kShadowPad),
                        K::Skin::Shadow, 13 * s);
    card_ = b.Panel(root, sc(0, 0, kW, card_height(PreviewKind::File)), false);
    frame_glow_ = b.SkinBox(card_, sc(-9, -9, kW + 18, card_height(PreviewKind::File) + 18),
                            K::Skin::Rounded, 22 * s);
    frame_ = b.SkinBox(card_, sc(-3, -3, kW + 6, card_height(PreviewKind::File) + 6),
                       K::Skin::Rounded, 16 * s);
    face_ = b.SkinBox(card_, sc(0, 0, kW, card_height(PreviewKind::File)),
                      light ? K::Skin::Rounded : K::Skin::Card, 13 * s);
    profile_face_ = b.SkinBox(card_, sc(0, 0, kW, card_height(PreviewKind::File)),
                              K::Skin::Rounded, 13 * s);
    well_ = b.SkinBox(card_, sc(kPad, kPad, kPicW, kPicH), K::Skin::Rounded, 0);
    icon_ = b.Image(card_, sc(kPad + (kPicW - kIcon) / 2, kPad + (kPicH - kIcon) / 2,
                              kIcon, kIcon), "");
    picture_ = b.Image(card_, sc(kPad, kPad, kPicW, kPicH), "");
    corners_ = b.SkinBox(card_, sc(kPad, kPad, kPicW, kPicH), K::Skin::Corners, 8 * s);
    name_ = b.Label(card_, text(kPad, kPad + kPicH + 38, kPicW, 21),
                    {21 * s_, K::kNormal, ink, K::kLeft, K::kEllipsis}, "");
    detail_ = b.Label(card_, text(kPad, kPad + kPicH + 66, kPicW, 18),
                      {18 * s_, K::kLight, secondary, K::kLeft, K::kEllipsis}, "");
    center_ = b.Label(card_, text(kPad, 150, kPicW, 18),
                      {18 * s_, K::kLight, secondary, K::kCentre, K::kEllipsis}, "");
    tile_name_ = b.Label(card_, text(kPad, 238, kPicW, 20),
                         {20 * s_, K::kNormal, ink, K::kCentre, K::kEllipsis}, "");
    tile_sub_ = b.Label(card_, text(kPad, 262, kPicW, 15),
                        {15 * s_, K::kLight, secondary, K::kCentre, K::kEllipsis}, "");
    tile_sub2_ = b.Label(card_, text(kPad, 286, kPicW, 15),
                         {15 * s_, K::kLight, secondary, K::kCentre, K::kEllipsis}, "");
    for (size_t i = 0; i < tiles_.size(); ++i) {
      const float radius = static_cast<float>(i * 5) / 100.0f * (kTile / 2) * s_;
      tiles_[i] = b.SkinBox(card_, sc((kW - kTile) / 2, 22, kTile, kTile),
                            K::Skin::Rounded, radius);
      b.Show(tiles_[i], false);
    }
    tile_icon_ = b.Image(card_, sc((kW - kTile) / 2, 22, kTile, kTile), "");
    b.Cover(tile_icon_);
    for (size_t i = 0; i < tile_masks_.size(); ++i) {
      const float radius = static_cast<float>(i * 5) / 100.0f * (kTile / 2) * s_;
      tile_masks_[i] = b.SkinBox(card_, sc((kW - kTile) / 2, 22, kTile, kTile),
                                 K::Skin::Corners, radius);
      b.Show(tile_masks_[i], false);
    }
    const float ax = (kW - kAvatar) / 2, ay = 50;
    const float ix = (kW - kAvatarZoom) / 2, iy = ay - (kAvatarZoom - kAvatar) / 2;
    avatar_back_ = b.SkinBox(card_, sc(ax, ay, kAvatar, kAvatar), K::Skin::Disc, 0);
    avatar_pic_ = b.Image(card_, sc(ix, iy, kAvatarZoom, kAvatarZoom), "");
    b.Cover(avatar_pic_);
    avatar_mask_ = b.SkinBox(card_, sc(ix, iy, kAvatarZoom, kAvatarZoom),
                             K::Skin::CircleHole, (kAvatar / 2) * s_);
    avatar_ring_ = b.SkinBox(card_, sc(ax - 3, ay - 3, kAvatar + 6, kAvatar + 6),
                             K::Skin::CircleRing, 3 * s_);
    avatar_icon_ = b.Image(card_, sc((kW - 124) / 2, ay + (kAvatar - 124) / 2, 124, 124), "");
    const float dx = ax + kAvatar - 34, dy = ay + kAvatar - 34;
    avatar_dot_ring_ = b.SkinBox(card_, sc(dx, dy, 42, 42), K::Skin::Disc, 0);
    avatar_dot_ = b.SkinBox(card_, sc(dx + 6, dy + 6, 30, 30), K::Skin::Disc, 0);
    b.Tint(face_, light ? face : K::kWhite, light ? 0.97f : 1.0f);
    b.Tint(profile_face_, face, 1);
    b.Tint(well_, light ? K::kDarkInk : K::Rgb{0, 0, 0}, light ? 0.07f : 0.3f);
    b.Tint(icon_, light ? K::kDarkInk : K::kWhite, 0.55f);
    b.Tint(corners_, face, 1);
    for (K::Widget mask : tile_masks_)
      b.Tint(mask, face, 1);
    b.Tint(avatar_mask_, face, 1);
    b.Tint(avatar_dot_ring_, face, 1);
    b.Tint(avatar_back_, light ? K::kDarkInk : K::kWhite, light ? 0.12f : 0.16f);
    b.Tint(avatar_ring_, light ? K::Rgb{0.76f, 0.78f, 0.82f}
                               : K::Rgb{0.36f, 0.39f, 0.46f}, 1);
    b.Tint(avatar_icon_, ink_, 0.5f);
    for (K::Widget w : {shadow_, card_, face_, profile_face_, well_, icon_,
                        picture_, corners_, name_, detail_, center_, tile_name_,
                        tile_sub_, tile_sub2_, tile_icon_, avatar_back_, avatar_ring_,
                        avatar_pic_, avatar_mask_, avatar_icon_, avatar_dot_ring_,
                        avatar_dot_, frame_glow_, frame_})
      b.Show(w, false);
  }
  void Frame(K::Backend &b, const Media &m, K::Box card, bool right, float row_y,
             float dt, uint64_t now, K::Rgb accent, bool force_hidden = false) {
    if (force_hidden) {
      if (a_ > 0 || was_on_) {
        shown_ = {};
        was_on_ = false;
        a_ = 0;
        y_ = -9999;
        for (K::Widget widget :
             {shadow_, card_, face_, profile_face_, well_, icon_, picture_,
              corners_, name_, detail_, center_, tile_name_, tile_sub_,
              tile_sub2_, tile_icon_, avatar_back_, avatar_ring_, avatar_pic_,
              avatar_mask_, avatar_icon_, avatar_dot_ring_, avatar_dot_,
              frame_glow_, frame_})
          b.Show(widget, false);
        for (K::Widget widget : tiles_)
          if (widget != K::kNone)
            b.Show(widget, false);
        for (K::Widget widget : tile_masks_)
          if (widget != K::kNone)
            b.Show(widget, false);
        for (K::Widget widget : clock_time_)
          if (widget != K::kNone)
            b.Show(widget, false);
        for (K::Widget widget : clock_date_)
          if (widget != K::kNone)
            b.Show(widget, false);
      }
      return;
    }
    const bool active = m.kind != PreviewKind::None;
    const bool on = active && (m.pinned || row_y >= 0);
    if (on)
      shown_ = m;
    if (on && (!was_on_ || frame_kind_ != shown_.kind)) {
      frame_at_ = now;
      frame_kind_ = shown_.kind;
    }
    was_on_ = on;
    a_ = K::Approach(a_, on ? 1.0f : 0.0f, dt, 0.07f);
    b.Show(shadow_, a_ > 0);
    b.Show(card_, a_ > 0);
    if (a_ <= 0) {
      y_ = -9999;
      b.Show(frame_glow_, false);
      b.Show(frame_, false);
      return;
    }
    const PreviewKind kind = shown_.kind;
    const float w = kW * s_, h = card_height(kind) * s_, gap = kGap * s_;
    const float x = std::clamp(right ? card.x + card.w + gap : card.x - gap - w,
                               24.0f, std::max(24.0f, 1896 - w));
    const float target = card.y + card.h / 2 - h / 2;
    if (on)
      y_ = K::Approach(y_, std::clamp(target, card.y, std::max(card.y, card.y + card.h - h)),
                       dt, 0.06f, 0.05f);
    b.Geometry(card_, {x, y_, w, h});
    const float ch = card_height(kind);
    b.Geometry(frame_glow_, sc(-9, -9, kW + 18, ch + 18));
    b.Geometry(frame_, sc(-3, -3, kW + 6, ch + 6));
    b.Geometry(face_, sc(0, 0, kW, ch));
    b.Geometry(profile_face_, sc(0, 0, kW, ch));
    const float ph = static_cast<float>(now % 6000000000ull) / 6000000000.0f * 6.2831853f;
    const float r = std::clamp(accent.r + 0.22f * std::sin(ph), 0.0f, 1.0f);
    const float g = std::clamp(accent.g + 0.22f * std::sin(ph + 2.0944f), 0.0f, 1.0f);
    const float bl = std::clamp(accent.b + 0.22f * std::sin(ph + 4.1888f), 0.0f, 1.0f);
    const float pulse = 0.5f + 0.5f * std::sin(
        static_cast<float>(now % 2400000000ull) / 2400000000.0f * 6.2831853f);
    const float flash = frame_at_ && now - frame_at_ < 260000
                           ? 1.0f - static_cast<float>(now - frame_at_) / 260000.0f
                           : 0.0f;
    const K::Rgb aurora{r, g, bl};
    b.Tint(frame_, K::Rgb{std::min(1.0f, r + 0.3f * flash),
                          std::min(1.0f, g + 0.3f * flash),
                          std::min(1.0f, bl + 0.3f * flash)}, 1.0f);
    b.Tint(frame_glow_, aurora, 0.16f + 0.12f * pulse + 0.22f * flash);
    b.Show(frame_glow_, true);
    b.Show(frame_, true);
    b.Geometry(shadow_, {x - K::kShadowPad * s_, y_ - K::kShadowPad * s_,
                         w + 2 * K::kShadowPad * s_, h + 2 * K::kShadowPad * s_});
    b.Alpha(card_, a_);
    b.Alpha(shadow_, a_);
    const bool flat_face =
        kind == PreviewKind::Profile || kind == PreviewKind::Tile;
    b.Show(face_, !flat_face);
    if (flat_face) {
      b.Tint(profile_face_, face_rgb_, 1);
      b.Show(profile_face_, true);
    } else {
      b.Show(profile_face_, false);
    }
    for (K::Widget widget : {well_, icon_, picture_, corners_, name_, detail_, center_,
                             tile_icon_, tile_name_, tile_sub_, tile_sub2_, avatar_back_,
                             avatar_ring_, avatar_pic_, avatar_mask_, avatar_icon_,
                             avatar_dot_ring_, avatar_dot_})
      b.Show(widget, false);
    for (K::Widget widget : tiles_)
      if (widget != K::kNone)
        b.Show(widget, false);
    for (K::Widget widget : tile_masks_)
      if (widget != K::kNone)
        b.Show(widget, false);
    for (K::Widget widget : clock_time_)
      if (widget != K::kNone)
        b.Show(widget, false);
    for (K::Widget widget : clock_date_)
      if (widget != K::kNone)
        b.Show(widget, false);
    auto place_text = [&](K::Widget label, const std::string &words, float x0,
                          float baseline, float width, float size, K::Rgb colour) {
      b.Geometry(label, text(x0, baseline, width, size));
      b.Tint(label, colour, 1);
      b.Text(label, words);
      b.Show(label, true);
    };
    switch (kind) {
    case PreviewKind::File: {
      b.Scale(picture_, 1.0f);
      b.Alpha(picture_, 1.0f);
      b.Tint(well_, light_ ? K::kDarkInk : K::Rgb{0, 0, 0}, light_ ? 0.07f : 0.3f);
      b.Geometry(well_, sc(kPad, kPad, kPicW, kPicH));
      b.Geometry(icon_, sc(kPad + (kPicW - kIcon) / 2, kPad + (kPicH - kIcon) / 2,
                           kIcon, kIcon));
      b.Geometry(picture_, sc(kPad, kPad, kPicW, kPicH));
      b.Geometry(corners_, sc(kPad, kPad, kPicW, kPicH));
      b.Tint(picture_, K::kWhite, 1.0f);
      b.Picture(icon_, shown_.icon);
      b.Tint(icon_, light_ ? K::kDarkInk : K::kWhite, 0.55f);
      for (K::Widget widget : {well_, icon_, picture_, corners_})
        b.Show(widget, true);
      place_text(name_, shown_.name, kPad, kPad + kPicH + 38, kPicW, 21, ink_);
      place_text(detail_, shown_.detail, kPad, kPad + kPicH + 66, kPicW, 18,
                 secondary_);
      if (shown_.picture != want_) {
        want_ = shown_.picture;
        want_at_ = now;
        b.Picture(picture_, "");
      }
      if (now - want_at_ >= 150000)
        b.Picture(picture_, want_);
      break;
    }
    case PreviewKind::Clock: {
      b.Tint(well_, light_ ? K::kDarkInk : K::Rgb{0, 0, 0}, light_ ? 0.07f : 0.3f);
      b.Geometry(well_, sc(kPad, kPad, kPicW, kPicH));
      b.Show(well_, true);
      if (!shown_.clock_on) {
        b.Geometry(icon_, sc(kPad + (kPicW - kIcon) / 2, kPad + (kPicH - kIcon) / 2,
                             kIcon, kIcon));
        b.Picture(icon_, shown_.icon);
        b.Tint(icon_, light_ ? K::kDarkInk : K::kWhite, 0.55f);
        b.Show(icon_, true);
        place_text(center_, shown_.detail, kPad, kPad + kPicH + 32, kPicW, 18,
                   secondary_);
        break;
      }
      const int time_size = std::clamp(shown_.clock_time_size, 24, 56);
      const int date_size = std::clamp(shown_.clock_date_size, 10, 28);
      const bool date = shown_.clock_date && !shown_.clock_date_text.empty();
      const float time_base = date ? 102.0f : 119.0f;
      const float time_gap = 12.0f + static_cast<float>(shown_.clock_date_gap) * 0.25f;
      const float date_base = std::clamp(
          time_base + time_size * 0.18f + time_gap + date_size * 0.55f,
          time_base + 8.0f, kPad + kPicH - 3.0f);
      const K::Widget tl = time_label(b, time_size);
      b.Geometry(tl, text(kPad, time_base, kPicW, static_cast<float>(time_size)));
      b.Tint(tl, shown_.clock_time_color, 1);
      b.Text(tl, shown_.clock_time);
      b.Show(tl, true);
      if (date) {
        const K::Widget dl = date_label(b, date_size);
        b.Geometry(dl, text(kPad, date_base, kPicW, static_cast<float>(date_size)));
        b.Tint(dl, shown_.clock_date_color, 1);
        b.Text(dl, shown_.clock_date_text);
        b.Show(dl, true);
      }
      break;
    }
    case PreviewKind::Tile: {
      int index = 0;
      if (shown_.tile_shape == 2)
        index = 20;
      else if (shown_.tile_shape == 1)
        index = std::clamp((shown_.tile_rounding + 2) / 5, 0, 20);
      const K::Widget shape = tiles_[static_cast<size_t>(index)];
      if (shape != K::kNone) {
        const K::Rgb tile = light_ ? K::Rgb{0.86f, 0.87f, 0.90f}
                                   : K::Rgb{0.16f, 0.18f, 0.23f};
        b.Tint(shape, tile, 1.0f);
        b.Show(shape, true);
      }
      b.Geometry(tile_icon_, sc((kW - kTile) / 2, 22, kTile, kTile));
      b.Picture(tile_icon_, shown_.tile_icon.empty()
                                ? std::string("cxml://ui3/iconid_games_and_apps")
                                : shown_.tile_icon);
      b.Tint(tile_icon_, shown_.tile_icon.empty()
                             ? (light_ ? K::kDarkInk : K::kWhite)
                             : K::kWhite,
             1.0f);
      b.Show(tile_icon_, true);
      const K::Widget mask = tile_masks_[static_cast<size_t>(index)];
      if (mask != K::kNone)
        b.Show(mask, true);
      if (!shown_.name.empty())
        place_text(tile_name_, shown_.name, kPad, 238, kPicW, 20, ink_);
      if (!shown_.detail.empty())
        place_text(tile_sub_, shown_.detail, kPad, 262, kPicW, 15, secondary_);
      break;
    }
    case PreviewKind::Qr: {
      const bool has_qr = shown_.qr_on && !shown_.picture.empty();
      qr_p_ = K::Approach(qr_p_, on && has_qr ? 1.0f : 0.0f, dt, 0.05f, 0.002f);
      if (has_qr) {
        const float q = K::EaseOut(qr_p_);
        b.Geometry(picture_, sc(40, 34, 280, 280));
        b.Tint(picture_, K::kWhite, 1.0f);
        b.Picture(picture_, shown_.picture);
        b.Alpha(picture_, qr_p_);
        b.Scale(picture_, 0.9f + 0.1f * q);
        b.Show(picture_, true);
        place_text(tile_sub_, shown_.detail, kPad, 352, kPicW, 15, secondary_);
      } else {
        qr_p_ = 0;
        b.Geometry(icon_, sc((kW - kIcon) / 2, 86, kIcon, kIcon));
        b.Picture(icon_, shown_.icon);
        b.Tint(icon_, light_ ? K::kDarkInk : K::kWhite, 0.55f);
        b.Show(icon_, true);
        place_text(tile_name_, shown_.name, kPad, 204, kPicW, 20, ink_);
        const size_t cut = shown_.detail.find('\n');
        const std::string first = shown_.detail.substr(0, cut);
        if (!first.empty())
          place_text(tile_sub_, first, kPad, 236, kPicW, 15, secondary_);
        if (cut != std::string::npos) {
          const std::string second = shown_.detail.substr(cut + 1);
          if (!second.empty())
            place_text(tile_sub2_, second, kPad, 262, kPicW, 15, secondary_);
        }
      }
      break;
    }
    case PreviewKind::Profile: {
      const float ax = (kW - kAvatar) / 2, ay = 50;
      const float ix = (kW - kAvatarZoom) / 2, iy = ay - (kAvatarZoom - kAvatar) / 2;
      b.Geometry(avatar_back_, sc(ax, ay, kAvatar, kAvatar));
      b.Geometry(avatar_ring_, sc(ax - 3, ay - 3, kAvatar + 6, kAvatar + 6));
      b.Geometry(avatar_pic_, sc(ix, iy, kAvatarZoom, kAvatarZoom));
      b.Geometry(avatar_mask_, sc(ix, iy, kAvatarZoom, kAvatarZoom));
      b.Geometry(avatar_icon_, sc((kW - 124) / 2, ay + (kAvatar - 124) / 2, 124, 124));
      b.Show(avatar_ring_, true);
      if (!shown_.avatar.empty()) {
        if (shown_.avatar != want_avatar_) {
          want_avatar_ = shown_.avatar;
          want_avatar_at_ = now;
          loaded_avatar_.clear();
          b.Picture(avatar_pic_, "");
        }
        if (loaded_avatar_.empty() && now - want_avatar_at_ >= 120000) {
          b.Picture(avatar_pic_, want_avatar_);
          loaded_avatar_ = want_avatar_;
        }
        if (!loaded_avatar_.empty()) {
          b.Show(avatar_pic_, true);
          b.Show(avatar_mask_, true);
        } else {
          b.Show(avatar_back_, true);
          b.Show(avatar_icon_, true);
        }
      } else {
        want_avatar_.clear();
        loaded_avatar_.clear();
        b.Show(avatar_back_, true);
        b.Show(avatar_icon_, true);
      }
      if (shown_.presence != 0) {
        b.Tint(avatar_dot_ring_, face_rgb_, 1);
        b.Tint(avatar_dot_, presence_color(shown_.presence), 1);
        b.Show(avatar_dot_ring_, true);
        b.Show(avatar_dot_, true);
      }
      if (!shown_.name.empty())
        place_text(center_, shown_.name, kPad, 314, kPicW, 18, secondary_);
      break;
    }
    case PreviewKind::System: {
      b.Geometry(picture_, sc((kW - 150) / 2, 18, 150, 150));
      b.Picture(picture_, shown_.picture);
      b.Tint(picture_, shown_.picture.rfind("cxml:", 0) == 0 ? ink_ : K::kWhite,
             1.0f);
      b.Alpha(picture_, 1.0f);
      b.Scale(picture_, 1.0f);
      b.Show(picture_, true);
      if (!shown_.name.empty())
        place_text(name_, shown_.name, kPad, 202, kPicW, 20, ink_);
      if (!shown_.detail.empty())
        place_text(detail_, shown_.detail, kPad, 230, kPicW, 16, secondary_);
      break;
    }
    case PreviewKind::None:
      break;
    }
  }
};

class Layout {
  static constexpr int kSlots = 12;
  static constexpr int kRailMax = 11;
  static constexpr float kPad = 24, kTop = 96, kBottom = 12, kRowH = 70,
                         kHeadH = 46, kTitle = 23, kRailStep = 84, kRailDisc = 64,
                         kRailIcon = 36, kRailGap = 28, kRailBorder = 8,
                         kRailBorderW = 3.5f, kRailHalo = 28;
  struct Slot {
    K::Widget title, value, lt, gt, icon, chevron, track, knob, base, fill,
        thumb, ring, swatch, title2, title3, under1, under2, styled, sw_thumb;
    std::vector<K::Widget> piece_fill, piece_border;
    int trim = K::kEllipsis;
    std::string long_value, short_value;
    float short_width = -1;
  };
  struct Plan {
    std::vector<std::string> title;
    std::vector<std::string> value;
    bool below = false;
    float x0 = 0, right = 0, h = kRowH;
    int lines = 1;
  };
  struct Ink {
    K::Rgb ink, secondary, head, line_fill;
    float line_base, highlight;
  };
  static constexpr int kMenuParticleMax = 100;
  struct MenuParticle {
    ParticleSim::Particle state{};
    float x = 0, y = 0, vx = 0, vy = 0;
    float size = 2, alpha = 0.3f, phase = 0, sway = 4;
    std::string texture;
  };
  Look look_{};
  float s_ = 1, w_ = 520, h_ = 810;
  float ts_ = kTitle;
  int tw_ = K::kNormal;
  Ink c_{};
  K::Widget root_ = K::kNone, veil_ = K::kNone, shadow_ = K::kNone,
            card_ = K::kNone, face_ = K::kNone, tile_ = K::kNone,
            menu_frame_glow_ = K::kNone, menu_frame_ = K::kNone,
            big_root_ = K::kNone,
            head_icon_ = K::kNone, head_[2]{K::kNone, K::kNone},
            list_ = K::kNone, highlight_ = K::kNone, rail_halo_ = K::kNone,
            rail_border_ = K::kNone, disc_ = K::kNone;
  K::Widget heads_[kGroups]{};
  K::Widget rail_[kRailMax]{};
  K::Widget big_veil_ = K::kNone, big_shadow_ = K::kNone, big_card_ = K::kNone,
            big_face_ = K::kNone, big_picture_ = K::kNone, big_title_ = K::kNone,
            big_box1_ = K::kNone, big_box2_ = K::kNone, big_h1_ = K::kNone,
            big_b1_ = K::kNone, big_h2_ = K::kNone, big_b2_ = K::kNone;
  Slot slot_[kSlots]{};
  K::Widget particle_layer_ = K::kNone;
  K::Widget particle_widgets_[kMenuParticleMax]{};
  std::array<MenuParticle, kMenuParticleMax> menu_particles_{};
  ParticleSim::Random particle_random_{};
  const ParticleSim::Preset *particle_preset_ = nullptr;
  std::string particle_textures_[3][4];
  std::string particle_pictures_[16];
  int particle_picture_count_ = 0;
  bool menu_particles_ready_ = false;
  bool open_ = false, known_ = false, out_ = false;
  float pop_ = 0, pop_from_ = 0;
  uint64_t pop_at_ = 0, last_ = 0, fade_at_ = 0, press_at_ = 0, aurora_at_ = 0;
  float big_a_ = 0;
  bool big_qr_mode_ = false;
  std::string big_qr_cache_, big_qr_title_, big_info_title_;
  std::string big_info_head_[2], big_info_text_[2];
  int dir_ = 1, presses_ = 0;
  View shown_{};
  std::string head_words_[2];
  int head_now_ = 0;
  uint64_t head_at_ = 0;
  float scroll_ = -9999, scroll_to_ = 0, focus_y_ = -9999, rail_y_ = -9999,
        disc_a_ = 0, rail_cx_ = 0, rail_cy_ = 0;
  std::vector<float> knob_, fill_;
  std::vector<int> switch_on_;
  std::vector<uint64_t> switch_at_;
  std::vector<Plan> plan_;
  float focus_h_ = kRowH;
  const AniketosTheme::ToggleStyles::Style *switch_style_ = nullptr;
  float rail_a_[kRailMax]{}, rail_ink_[kRailMax]{};
  K::Rgb accent_{0.25f, 0.55f, 1.0f};
  K::FocusSpot spot_{};
  MediaPane media_;
  K::Box sc(float x, float y, float w, float h) const {
    return {x * s_, y * s_, w * s_, h * s_};
  }
  K::Box text(float x, float baseline, float w, float size) const {
    return K::TextBox(x * s_, baseline * s_, w * s_, size * s_);
  }
  K::TextStyle style(float size, int weight, K::Rgb colour,
                     int align = K::kLeft) const {
    return {size * s_, weight, colour, align, K::kEllipsis};
  }
  static float since(uint64_t now, uint64_t at, float ms) {
    return at ? static_cast<float>(now - at) / (ms * 1000.0f) : 1.0f;
  }
  static K::Rgb mix(K::Rgb a, K::Rgb b, float t) {
    return {a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t};
  }

public:

  bool Create(K::Backend &b, const Look &look, bool open_now = false) {
    look_ = look;
    s_ = std::clamp(look.scale, 0.6f, 1.5f);
    w_ = std::clamp(look.width * 520.0f / 450.0f, 420.0f, 760.0f);
    h_ = std::min(810.0f, 1032.0f / s_);
    ts_ = kTitle * std::clamp(look.text, 0.8f, 1.3f);
    tw_ = look.weight;
    switch_style_ = AniketosTheme::ToggleStyles::StyleAt(look.toggle);
    c_ = look.light
             ? Ink{{21 / 255.f, 22 / 255.f, 26 / 255.f},
                   {94 / 255.f, 98 / 255.f, 108 / 255.f},
                   {60 / 255.f, 63 / 255.f, 70 / 255.f},
                   {110 / 255.f, 114 / 255.f, 124 / 255.f}, 0.12f, 0.06f}
             : Ink{K::kWhite, K::kSecondary, K::kHeaderInk, K::kBarFill, 0.15f,
                   K::kFocusFill};
    const K::Rgb under = look.light ? K::kDarkInk : K::kWhite;
    root_ = b.Panel(K::kScreen, {0, 0, 1920, 1080}, false);
    veil_ = b.SkinBox(root_, {0, 0, 1920, 1080}, K::Skin::Veil, 0);
    shadow_ = b.SkinBox(root_, sc(0, 0, w_ + 2 * K::kShadowPad,
                                  h_ + 2 * K::kShadowPad),
                        K::Skin::Shadow, 13 * s_);
    rail_halo_ = b.SkinBox(
        root_, sc(0, 0, kRailDisc + kRailHalo, kRailDisc + kRailHalo),
        K::Skin::Disc, 0);
    rail_border_ = b.SkinBox(
        root_, sc(0, 0, kRailDisc + kRailBorder, kRailDisc + kRailBorder),
        K::Skin::CircleRing,
        kRailBorderW * s_ * std::clamp(look.rail_size, 0.5f, 1.5f));
    disc_ = b.SkinBox(root_, sc(0, 0, kRailDisc, kRailDisc), K::Skin::Disc, 0);
    for (K::Widget &icon : rail_)
      icon = b.Image(root_, sc(0, 0, kRailIcon, kRailIcon), "");
    card_ = b.Panel(root_, sc(0, 0, w_, h_), false);
    menu_frame_glow_ = b.SkinBox(
        card_, sc(-8, -8, w_ + 16, h_ + 16), K::Skin::Rounded, 21 * s_);
    menu_frame_ = b.SkinBox(
        card_, sc(-3, -3, w_ + 6, h_ + 6), K::Skin::Rounded, 16 * s_);
    face_ = b.SkinBox(card_, sc(0, 0, w_, h_),
                      look.light ? K::Skin::Rounded : K::Skin::Card, 13 * s_);
    if (look.particles) {
      particle_layer_ = b.Panel(card_, sc(0, 0, w_, h_), true);
      for (K::Widget &particle : particle_widgets_)
        particle = b.Image(particle_layer_, sc(0, 0, 1, 1), "");
    }
    tile_ = b.SkinBox(card_, sc(kPad, kPad, 48, 48), K::Skin::Rounded, 6 * s_);
    head_icon_ = b.Image(card_, sc(kPad, kPad, 48, 48), "");
    for (K::Widget &head : head_)
      head = b.Label(card_, text(90.5f, 56.5f, w_ - 90.5f - kPad, 26),
                     style(26, K::kLight, c_.head), "");
    list_ = b.Panel(card_, sc(0, kTop, w_, h_ - kTop - kBottom), true);
    highlight_ = b.SkinBox(list_, sc(12, 0, w_ - 24, kRowH - 6),
                           K::Skin::Rounded, 10 * s_);
    for (K::Widget &head : heads_)
      head = b.Label(list_, text(kPad, 32, w_ - 2 * kPad, 17),
                     style(17, K::kBold, c_.secondary), "");
    for (Slot &s : slot_) {
      s.title = b.Label(list_, text(kPad, 43, 200, ts_),
                        style(ts_, tw_, c_.ink), "");
      s.value = b.Label(list_, text(kPad, 43, 200, ts_),
                        style(ts_, K::kLight, c_.secondary, K::kRight), "");
      s.lt = b.Label(list_, text(0, 43, 20, ts_),
                     style(ts_, K::kLight, c_.secondary, K::kCentre),
                     "\xE2\x80\xB9");
      s.gt = b.Label(list_, text(0, 43, 20, ts_),
                     style(ts_, K::kLight, c_.secondary, K::kCentre),
                     "\xE2\x80\xBA");
      s.icon = b.Image(list_, sc(kPad, 19, 32, 32), "");
      s.chevron = b.Image(list_, sc(0, 21, 28, 28), K::Icon("iconid_arrow_right"));
      s.track = b.SkinBox(list_, sc(0, 19, 64, 32), K::Skin::Pill, 16 * s_);
      s.sw_thumb = b.SkinBox(list_, sc(0, 0, 26, 26), K::Skin::Disc, 0);
      s.knob = b.Image(list_, sc(0, 11, 48, 48),
                       K::Icon("image_switch_knob_highlight"));
      s.base = b.SkinBox(list_, sc(kPad, 54, w_ - 2 * kPad, 4), K::Skin::Rounded, 0);
      s.fill = b.SkinBox(list_, sc(kPad, 54, 1, 4), K::Skin::Rounded, 0);
      s.thumb = b.SkinBox(list_, sc(0, 0, 18, 18), K::Skin::Disc, 0);
      s.ring = b.SkinBox(list_, sc(0, 0, 30, 30), K::Skin::Ring, 15 * s_);
      s.swatch = b.SkinBox(list_, sc(0, 0, 26, 26), K::Skin::Disc, 0);
      s.title2 = b.Label(list_, text(kPad, 43, 200, ts_), style(ts_, tw_, c_.ink), "");
      s.title3 = b.Label(list_, text(kPad, 43, 200, ts_), style(ts_, tw_, c_.ink), "");
      s.under1 = b.Label(list_, text(kPad, 43, 200, ts_),
                         style(ts_, K::kLight, c_.secondary), "");
      s.under2 = b.Label(list_, text(kPad, 43, 200, ts_),
                         style(ts_, K::kLight, c_.secondary), "");
      s.styled = b.Panel(list_, sc(0, 0, 64, 32), switch_style_ && switch_style_->clip);
      s.piece_fill.clear();
      s.piece_border.clear();
      if (switch_style_)
        for (const auto &part : switch_style_->pieces) {
          const auto at = AniketosTheme::ToggleStyles::ShapeOf(
              *switch_style_, part, false, 0, true);
          s.piece_fill.push_back(b.SkinBox(
              s.styled, sc(at.x, at.y, std::max(at.w, 0.5f), std::max(at.h, 0.5f)),
              K::Skin::Disc, 0));
          s.piece_border.push_back(
              at.border_width > 0
                  ? b.SkinBox(s.styled,
                              sc(at.x, at.y, std::max(at.w, 0.5f), std::max(at.h, 0.5f)),
                              K::Skin::Outline, at.border_width * s_)
                  : K::kNone);
        }
      b.Tint(s.chevron, c_.secondary, 1);
      b.Tint(s.thumb, K::kWhite, 1);
      b.Tint(s.icon, c_.ink, 1);
    }
    media_.Create(b, root_, s_, look.light, c_.ink, c_.secondary);
    big_root_ = b.Panel(K::kScreen, {0, 0, 1920, 1080}, false);
    big_veil_ = b.SkinBox(big_root_, {0, 0, 1920, 1080}, K::Skin::Veil, 0);
    b.Tint(big_veil_, K::kWhite, look.light ? 0.45f : 0.6f);
    big_shadow_ = b.SkinBox(big_root_, sc(0, 0, 1, 1), K::Skin::Shadow, 13 * s_);
    big_card_ = b.Panel(big_root_, sc(0, 0, 1, 1), false);
    big_face_ = b.SkinBox(big_card_, {0, 0, 1, 1},
                          look.light ? K::Skin::Rounded : K::Skin::Card, 24 * s_);
    big_box1_ = b.SkinBox(big_card_, {0, 0, 1, 1}, K::Skin::Rounded, 18 * s_);
    big_box2_ = b.SkinBox(big_card_, {0, 0, 1, 1}, K::Skin::Rounded, 18 * s_);
    b.Tint(big_box1_, look.light ? K::kDarkInk : K::kWhite,
           look.light ? 0.05f : 0.08f);
    b.Tint(big_box2_, look.light ? K::kDarkInk : K::kWhite,
           look.light ? 0.05f : 0.08f);
    big_picture_ = b.Image(big_card_, {0, 0, 1, 1}, "");
    big_title_ = b.Label(big_card_, text(0, 0, 1, 26),
                         style(26, K::kLight, c_.head, K::kCentre), "");
    big_h1_ = b.Label(big_card_, text(0, 0, 1, 22),
                      style(22, K::kBold, c_.ink), "");
    big_b1_ = b.Label(big_card_, text(0, 0, 1, 20),
                      style(20, K::kLight, c_.secondary), "");
    big_h2_ = b.Label(big_card_, text(0, 0, 1, 22),
                      style(22, K::kBold, c_.ink), "");
    big_b2_ = b.Label(big_card_, text(0, 0, 1, 20),
                      style(20, K::kLight, c_.secondary), "");
    b.Tint(big_face_, look.light ? K::Rgb{246 / 255.f, 247 / 255.f, 249 / 255.f}
                                 : K::kWhite, 1.0f);
    for (K::Widget w : {big_root_, big_veil_, big_shadow_, big_card_, big_face_,
                        big_picture_, big_title_, big_box1_, big_box2_, big_h1_,
                        big_b1_, big_h2_, big_b2_})
      b.Show(w, false);
    b.Tint(veil_, K::kWhite, look.light ? 0.6f : 1.0f);
    b.Tint(face_, look.light ? K::Rgb{246 / 255.f, 247 / 255.f, 249 / 255.f}
                             : K::kWhite,
           look.light ? 0.97f : 1.0f);
    b.Tint(tile_, under, 1);
    b.Tint(head_icon_, look.light ? K::kWhite : K::kDarkInk, 1);
    b.Tint(highlight_, under, c_.highlight);
    b.Tint(disc_, K::kWhite, 1);
    open_ = open_now;
    pop_ = pop_from_ = open_now ? 1.0f : 0.0f;
    known_ = false;
    b.Show(root_, open_now);
    return b.Ok();
  }
  bool Closed() const { return !open_ && pop_ <= 0; }
  bool RailCenter(float &x, float &y) const {
    if (!known_)
      return false;
    x = rail_cx_;
    y = rail_cy_;
    return true;
  }
  void Frame(K::Backend &b, const View &v, bool open, uint64_t now) {
    const float dt =
        last_ ? std::min(0.1f, static_cast<float>(now - last_) / 1e6f) : 1 / 60.0f;
    last_ = now;
    accent_ = v.accent;
    if (open != open_) {
      open_ = open;
      pop_at_ = now;
      pop_from_ = pop_;
      aurora_at_ = now;
    }
    const float e = K::EaseOut(since(now, pop_at_, open_ ? 260 : 180));
    pop_ = open_ ? pop_from_ + (1 - pop_from_) * e : pop_from_ * (1 - e);
    if (open_ ? pop_ > 0.998f : pop_ < 0.002f)
      pop_ = open_ ? 1.0f : 0.0f;
    b.Show(root_, open_ || pop_ > 0);
    b.Alpha(root_, pop_ * std::clamp(look_.opacity, 0.0f, 1.0f));
    b.Scale(card_, 0.94f + 0.06f * pop_);
    b.Scale(shadow_, 0.94f + 0.06f * pop_);
    if (!open_) {
      b.Focus({}, v.presses);
      if (pop_ <= 0) {
        known_ = false;
        return;
      }
    }
    if (!known_) {
      known_ = true;
      shown_ = v;
      out_ = false;
      fade_at_ = 0;
      head_words_[0] = head_words_[1] = "";
      presses_ = v.presses;
      reset_page();
    }
    if (v.page != shown_.page && !out_) {
      out_ = true;
      fade_at_ = now;
      dir_ = v.depth >= shown_.depth ? 1 : -1;
      aurora_at_ = now;
    }
    float list_a = 1, slide = 0;
    if (out_) {
      const float t = std::min(1.0f, since(now, fade_at_, 110));
      list_a = 1 - K::Smooth(t);
      slide = -dir_ * 16 * K::Smooth(t);
      if (t >= 1) {
        out_ = false;
        fade_at_ = now;
        shown_ = v;
        reset_page();
        list_a = 0;
        slide = dir_ * 16;
      }
    } else {
      shown_ = v;
      if (knob_.size() != shown_.rows.size())
        reset_rows();
      const float t = K::Smooth(since(now, fade_at_, 200));
      list_a = t;
      slide = dir_ * 16 * (1 - t);
    }
    const bool rail = !v.rail.empty();
    const int side = std::clamp(v.rail_side, 0, 4);
    const bool horizontal =
        side == 2 || side == 3 || (side == 4 && v.rail_horizontal);
    const bool free_rail = side == 4;
    const float rail_scale = std::clamp(look_.rail_size, 0.5f, 1.5f);
    const float rail_disc = kRailDisc * rail_scale;
    const float rail_gap = kRailGap * rail_scale;
    const float rail_pad = rail ? (rail_disc + rail_gap) * s_ : 0;
    const float rail_w = rail && !horizontal && !free_rail ? rail_pad : 0;
    const float rail_h = rail && horizontal ? rail_pad : 0;
    const float gw = (rail_w + w_) * s_, gh = h_ * s_ + rail_h;
    const float gx = std::clamp(v.x - gw / 2, 24.0f, std::max(24.0f, 1896 - gw));
    const float gy = std::clamp(v.y - gh / 2, 24.0f, std::max(24.0f, 1056 - gh));
    const bool rail_left = side == 1;
    float cx = gx, cy = gy;
    float rail_x = gx + (w_ + rail_gap + rail_disc / 2) * s_;
    float rail_y = gy + gh / 2;
    if (free_rail) {
      rail_x = v.rail_x;
      rail_y = v.rail_y;
    } else if (horizontal) {
      cx = gx;
      cy = side == 3 ? gy + rail_h : gy;
      rail_x = gx + gw / 2;
      rail_y = side == 3
                   ? gy + rail_disc / 2 * s_
                   : gy + h_ * s_ + rail_gap * s_ + rail_disc / 2 * s_;
    } else if (rail_left) {
      cx = gx + rail_w;
      rail_x = gx + rail_disc / 2 * s_;
    }
    b.Geometry(card_, {cx, cy, w_ * s_, h_ * s_});
    b.Geometry(shadow_, {cx - K::kShadowPad * s_, cy - K::kShadowPad * s_,
                         (w_ + 2 * K::kShadowPad) * s_,
                         (h_ + 2 * K::kShadowPad) * s_});
    const float aph = static_cast<float>(now % 6000000000ull) / 6000000000.0f * 6.2831853f;
    const float ar = std::clamp(accent_.r + 0.22f * std::sin(aph), 0.0f, 1.0f);
    const float ag = std::clamp(accent_.g + 0.22f * std::sin(aph + 2.0944f), 0.0f, 1.0f);
    const float ab = std::clamp(accent_.b + 0.22f * std::sin(aph + 4.1888f), 0.0f, 1.0f);
    const float apulse = 0.5f + 0.5f * std::sin(
        static_cast<float>(now % 2400000000ull) / 2400000000.0f * 6.2831853f);
    const float aflash = aurora_at_ && now - aurora_at_ < 260000
                             ? 1.0f - static_cast<float>(now - aurora_at_) / 260000.0f
                             : 0.0f;
    const K::Rgb aurora{ar, ag, ab};
    menu_particles(b, dt, aurora);
    b.Tint(menu_frame_, K::Rgb{std::min(1.0f, ar + 0.3f * aflash),
                               std::min(1.0f, ag + 0.3f * aflash),
                               std::min(1.0f, ab + 0.3f * aflash)}, 1.0f);
    b.Tint(menu_frame_glow_, aurora, 0.12f + 0.08f * apulse + 0.2f * aflash);
    header(b, now);
    K::FocusSpot spot =
        rail_part(b, v, rail_x, rail_y, horizontal, dt, aurora, apulse, aflash);
    const K::FocusSpot row = list(b, dt, now, list_a, slide, cx, cy);
    const bool rail_on_left =
        free_rail ? rail_cx_ < cx + w_ * s_ / 2
                  : horizontal ? v.x < 960.0f : rail_left;
    const bool hide_preview = !shown_.big_info_title.empty();
    media_.Frame(b, hide_preview ? Media{} : shown_.media,
                 {cx, cy, w_ * s_, h_ * s_}, rail_on_left,
                 row.id >= 0 ? row.box.y : -1, dt, now, accent_, hide_preview);
    if (!shown_.rail_focused && !out_)
      spot = row;
    if (spot.id < 0 && out_)
      spot = spot_;
    spot_ = spot;
    if (v.presses != presses_) {
      presses_ = v.presses;
      press_at_ = now;
    }
    const bool want_qr = open_ && !out_ && !v.big_qr.empty();
    const bool want_info = open_ && !out_ && !v.big_info_title.empty();
    if (want_qr) {
      big_qr_mode_ = true;
      big_qr_cache_ = v.big_qr;
      big_qr_title_ = v.big_qr_title;
    } else if (want_info) {
      big_qr_mode_ = false;
      big_info_title_ = v.big_info_title;
      for (int i = 0; i < 2; ++i) {
        big_info_head_[i] = v.big_info_head[i];
        big_info_text_[i] = v.big_info_text[i];
      }
    }
    big_a_ = K::Approach(big_a_, (want_qr || want_info) ? 1.0f : 0.0f, dt, 0.05f,
                         0.002f);
    const bool big = big_a_ > 0.002f;
    const bool show_qr = big && big_qr_mode_;
    const bool show_info = big && !big_qr_mode_;
    const float big_e = K::EaseOut(big_a_);
    const float big_scale = 0.92f + 0.08f * big_e;
    for (K::Widget w : {big_root_, big_veil_, big_shadow_, big_card_, big_face_})
      b.Show(w, big);
    b.Alpha(big_veil_, big_a_);
    b.Alpha(big_shadow_, big_a_);
    b.Alpha(big_card_, big_a_);
    b.Scale(big_card_, big_scale);
    b.Scale(big_shadow_, big_scale);
    b.Show(big_title_, big);
    b.Show(big_picture_, show_qr);
    for (K::Widget w : {big_box1_, big_box2_, big_h1_, big_b1_, big_h2_, big_b2_})
      b.Show(w, show_info);
    if (big) {
      const float qw = (big_qr_mode_ ? 600.0f : 920.0f) * s_;
      const float qh = (big_qr_mode_ ? 660.0f : 360.0f) * s_;
      const float qx = (1920 - qw) / 2, qy = (1080 - qh) / 2;
      b.Geometry(big_veil_, {0, 0, 1920, 1080});
      b.Geometry(big_card_, {qx, qy, qw, qh});
      b.Geometry(big_face_, {0, 0, qw, qh});
      b.Geometry(big_shadow_, {qx - K::kShadowPad * s_, qy - K::kShadowPad * s_,
                               qw + 2 * K::kShadowPad * s_,
                               qh + 2 * K::kShadowPad * s_});
      if (big_qr_mode_) {
        b.Geometry(big_picture_, {40 * s_, 32 * s_, 520 * s_, 520 * s_});
        b.Picture(big_picture_, big_qr_cache_);
        b.Text(big_title_, big_qr_title_);
        b.Geometry(big_title_, text(24, 612, 600 - 48, 24));
      } else {
        b.Geometry(big_box1_, sc(48, 96, 824, 92));
        b.Geometry(big_box2_, sc(48, 204, 824, 92));
        b.Text(big_title_, big_info_title_);
        b.Geometry(big_title_, text(56, 68, 920 - 112, 30));
        b.Text(big_h1_, big_info_head_[0]);
        b.Geometry(big_h1_, text(68, 132, 920 - 136, 22));
        b.Text(big_b1_, big_info_text_[0]);
        b.Geometry(big_b1_, text(68, 168, 920 - 136, 20));
        b.Text(big_h2_, big_info_head_[1]);
        b.Geometry(big_h2_, text(68, 240, 920 - 136, 22));
        b.Text(big_b2_, big_info_text_[1]);
        b.Geometry(big_b2_, text(68, 276, 920 - 136, 20));
      }
    }
    b.Focus(big ? K::FocusSpot{} : open_ ? spot : K::FocusSpot{}, v.presses);
  }

private:
  void reset_rows() {
    const size_t count = shown_.rows.size();
    knob_.assign(count, -9999);
    fill_.assign(count, -9999);
    switch_on_.assign(count, -1);
    switch_at_.assign(count, 0);
  }
  void reset_page() {
    scroll_ = focus_y_ = -9999;
    scroll_to_ = 0;
    reset_rows();
  }
  static std::array<K::Widget, 19> widgets(const Slot &s) {
    return {s.title, s.value, s.lt, s.gt, s.icon, s.chevron, s.track, s.knob,
            s.base, s.fill, s.thumb, s.ring, s.swatch, s.title2, s.title3,
            s.under1, s.under2, s.styled, s.sw_thumb};
  }
  void sides(const Row &r, float &x0, float &right) const {
    x0 = kPad;
    right = w_ - kPad;
    if (!r.icon.empty())
      x0 = kPad + 48;
    switch (r.kind) {
    case RowKind::Page:
      right -= 28 + 12;
      break;
    case RowKind::Toggle:
      right -= 64 + 16;
      break;
    case RowKind::Colour:
      right -= 26 + 12;
      break;
    default:
      break;
    }
  }
  float line_h() const { return ts_ * 1.35f; }
  Plan plan_of(const Row &r) const {
    Plan p;
    if (r.kind == RowKind::Separator) {
      p.x0 = kPad;
      p.right = w_ - kPad;
      p.h = 22;
      p.lines = 0;
      return p;
    }
    sides(r, p.x0, p.right);
    const bool value = !r.value.empty() && r.kind != RowKind::Page &&
                       r.kind != RowKind::Toggle;
    constexpr float kSure = 1.08f;
    const float avail = p.right - p.x0;
    const float title_w = K::TextWidth(r.title, ts_, tw_) * kSure;
    const float arrows = r.kind == RowKind::Choice ? 44 : 0;
    const float words =
        value ? K::TextWidth(r.value, ts_, K::kLight) * kSure : 0;
    if (value && r.kind == RowKind::Choice) {
      const float title_avail =
          std::max(40.0f, avail - words - arrows - 16.0f);
      p.title = WrapLines(r.title, title_avail / kSure, ts_, tw_, 3);
    } else {
      if (value)
        p.below = title_w + 16 + words + 8 + arrows > avail;
      p.title = WrapLines(r.title, (avail - 8) / kSure, ts_, tw_, 3);
    }
    if (p.below)
      p.value = WrapLines(r.value,
                          (w_ - kPad - p.x0 - (r.kind == RowKind::Choice ? 52 : 8)) / kSure,
                          ts_, K::kLight, 2);
    p.lines = static_cast<int>(p.title.size() + p.value.size());
    p.h = kRowH + (p.lines - 1) * line_h();
    return p;
  }
  void hide_slot(K::Backend &b, const Slot &s) {
    for (K::Widget w : widgets(s))
      b.Show(w, false);
  }
  void header(K::Backend &b, uint64_t now) {
    b.Picture(head_icon_, shown_.icon);
    const std::string &words = shown_.title;
    if (words != head_words_[head_now_]) {
      const bool first = head_words_[head_now_].empty();
      head_now_ ^= 1;
      head_words_[head_now_] = words;
      head_at_ = first ? 0 : now;
      if (first)
        head_words_[head_now_ ^ 1].clear();
    }
    const float t = K::EaseOut(since(now, head_at_, 180));
    b.Text(head_[head_now_], head_words_[head_now_]);
    b.Alpha(head_[head_now_], t);
    b.Show(head_[head_now_], true);
    b.Text(head_[head_now_ ^ 1], head_words_[head_now_ ^ 1]);
    b.Alpha(head_[head_now_ ^ 1], 1 - t);
    b.Show(head_[head_now_ ^ 1], t < 1 && !head_words_[head_now_ ^ 1].empty());
  }
  void reset_menu_particles() {
    const int style =
        std::clamp(look_.particle_style, 0, HomeParticles::StyleCount() - 1);
    particle_random_ = ParticleSim::Random{};
    particle_preset_ = nullptr;
    particle_picture_count_ = 0;
    if (style == 0) {
      const std::vector<std::string> pictures = HomeParticles::Textures(0);
      particle_picture_count_ = static_cast<int>(std::min<size_t>(
          pictures.size(), std::size(particle_pictures_)));
      for (int i = 0; i < particle_picture_count_; ++i)
        particle_pictures_[i] = pictures[static_cast<size_t>(i)];
      for (MenuParticle &p : menu_particles_) {
        p.x = 10.0f + particle_random_.next() * std::max(1.0f, w_ - 20.0f);
        p.y = 10.0f + particle_random_.next() * std::max(1.0f, h_ - 20.0f);
        p.vx = (particle_random_.next() - 0.5f) * 8.0f;
        p.vy = -(8.0f + particle_random_.next() * 18.0f);
        p.size = 1.6f + particle_random_.next() * 2.8f;
        p.alpha = 0.18f + particle_random_.next() * 0.32f;
        p.phase = particle_random_.next() * 6.2831853f;
        p.sway = 2.0f + particle_random_.next() * 8.0f;
        p.texture.clear();
      }
    } else {
      particle_preset_ = &ParticleSim::PresetAt(style - 1);
      for (int layer = 0; layer < 3; ++layer)
        for (int texture = 0; texture < 4; ++texture) {
          const char *name = particle_preset_->layers[layer].textures[texture];
          particle_textures_[layer][texture] =
              particle_preset_->layers[layer].share > 0 && name
                  ? HomeParticles::TexturePath(name)
                  : std::string();
        }
      for (int i = 0; i < kMenuParticleMax; ++i) {
        MenuParticle &p = menu_particles_[i];
        p.state = ParticleSim::Particle{};
        const int layer = ParticleSim::LayerFor(*particle_preset_, i,
                                                kMenuParticleMax);
        ParticleSim::Spawn(p.state, *particle_preset_, layer, particle_random_,
                           1920.0f, 1080.0f, true);
        p.texture.clear();
      }
    }
    menu_particles_ready_ = true;
  }
  const std::string &particle_texture(const MenuParticle &p) const {
    static const std::string empty;
    if (!particle_preset_)
      return empty;
    const int layer = std::clamp(static_cast<int>(p.state.layer), 0, 2);
    const int texture = std::clamp(static_cast<int>(p.state.texture), 0, 3);
    if (!particle_textures_[layer][texture].empty())
      return particle_textures_[layer][texture];
    for (int i = 0; i < 4; ++i)
      if (!particle_textures_[layer][i].empty())
        return particle_textures_[layer][i];
    return empty;
  }
  void menu_particles(K::Backend &b, float dt, K::Rgb accent) {
    if (!look_.particles || particle_layer_ == K::kNone)
      return;
    const int count = std::clamp(look_.particle_count, 0, kMenuParticleMax);
    if (!menu_particles_ready_)
      reset_menu_particles();
    const float speed = std::clamp(look_.particle_speed, 0.25f, 2.0f);
    const int style =
        std::clamp(look_.particle_style, 0, HomeParticles::StyleCount() - 1);
    if (style == 0) {
      const K::Rgb colour = mix(accent, K::kWhite, 0.2f);
      for (int i = 0; i < kMenuParticleMax; ++i) {
        const K::Widget widget = particle_widgets_[i];
        if (i >= count || particle_picture_count_ == 0) {
          b.Show(widget, false);
          continue;
        }
        MenuParticle &p = menu_particles_[i];
        p.phase += dt * (1.2f + p.sway * 0.12f) * speed;
        p.x += p.vx * dt * speed;
        p.y += p.vy * dt * speed;
        if (p.x < 8.0f)
          p.x = w_ - 8.0f;
        else if (p.x > w_ - 8.0f)
          p.x = 8.0f;
        if (p.y < 8.0f)
          p.y = h_ - 8.0f;
        else if (p.y > h_ - 8.0f)
          p.y = 8.0f;
        const float x =
            std::clamp(p.x + std::sin(p.phase) * p.sway, 4.0f, w_ - 4.0f);
        const float alpha =
            p.alpha * (0.75f + 0.25f * std::sin(p.phase * 0.7f + i));
        const std::string &path =
            particle_pictures_[(i * 7) % particle_picture_count_];
        if (p.texture != path) {
          b.Picture(widget, path);
          p.texture = path;
        }
        b.Geometry(widget,
                   sc(x - p.size / 2.0f, p.y - p.size / 2.0f, p.size, p.size));
        b.Tint(widget, colour, alpha);
        b.Show(widget, true);
      }
      return;
    }
    if (!particle_preset_)
      return;
    const float scale = std::min(w_ / 1920.0f, h_ / 1080.0f);
    for (int i = 0; i < kMenuParticleMax; ++i) {
      const K::Widget widget = particle_widgets_[i];
      if (i >= count) {
        b.Show(widget, false);
        continue;
      }
      MenuParticle &p = menu_particles_[i];
      ParticleSim::Particle &state = p.state;
      if (!ParticleSim::Step(state, *particle_preset_, dt * speed, 1920.0f,
                             1080.0f)) {
        const int layer = std::clamp(static_cast<int>(state.layer), 0, 2);
        state = ParticleSim::Particle{};
        state.layer = static_cast<uint8_t>(layer);
        ParticleSim::Spawn(state, *particle_preset_, layer, particle_random_,
                           1920.0f, 1080.0f, false);
      }
      const std::string &path = particle_texture(p);
      if (path.empty()) {
        b.Show(widget, false);
        continue;
      }
      if (p.texture != path) {
        b.Picture(widget, path);
        p.texture = path;
      }
      const float opacity =
          ParticleSim::Opacity(state, *particle_preset_);
      const float x = state.x / 1920.0f * w_;
      const float y = state.y / 1080.0f * h_;
      const float size =
          std::clamp(state.size * scale * 1.7f, 2.0f, 56.0f);
      const uint32_t rgb = state.color;
      const K::Rgb preset_colour{((rgb >> 16) & 255) / 255.0f,
                                 ((rgb >> 8) & 255) / 255.0f,
                                 (rgb & 255) / 255.0f};
      const K::Rgb colour = mix(preset_colour, accent, 0.65f);
      b.Geometry(widget, sc(x - size / 2.0f, y - size / 2.0f, size, size));
      b.Tint(widget, colour, std::clamp(opacity, 0.0f, 1.0f));
      b.Show(widget, opacity > 0.01f);
    }
  }
  K::FocusSpot rail_part(K::Backend &b, const View &v, float x, float y,
                         bool horizontal, float dt, K::Rgb halo, float pulse,
                         float flash) {
    const int n = std::min(static_cast<int>(v.rail.size()), kRailMax);
    const float scale = std::clamp(look_.rail_size, 0.5f, 1.5f);
    const float disc = kRailDisc * scale * s_;
    const float max_span = (horizontal ? 1920.0f : 1056.0f) - 48.0f - disc;
    float step = kRailStep * scale * s_;
    if (n > 1 && step * (n - 1) > max_span)
      step = max_span / (n - 1);
    const float half = step * std::max(0, n - 1) / 2.0f + disc / 2.0f;
    if (horizontal) {
      x = std::clamp(x, 24.0f + half, 1896.0f - half);
      y = std::clamp(y, 24.0f + disc / 2.0f, 1056.0f - disc / 2.0f);
    } else {
      x = std::clamp(x, 24.0f + disc / 2.0f, 1896.0f - disc / 2.0f);
      y = std::clamp(y, 24.0f + half, 1056.0f - half);
    }
    rail_cx_ = x;
    rail_cy_ = y;
    const bool active = v.rail_at >= 0 && v.rail_at < n;
    const bool focused = v.rail_focused && active;
    K::FocusSpot spot{};
    const float x0 = x - step * (n - 1) / 2.0f;
    const float y0 = y - step * (n - 1) / 2.0f;
    const float base = horizontal ? y : x;
    const float curve_dir =
        horizontal ? (v.rail_side == 3 ? -1.0f : 1.0f)
                   : (v.rail_side == 1 ? -1.0f : 1.0f);
    const float axis_limit = horizontal ? 1056.0f : 1896.0f;
    const float room = curve_dir > 0.0f
                           ? axis_limit - disc / 2.0f - base
                           : base - disc / 2.0f - 24.0f;
    const float curve = std::clamp(
        std::clamp(look_.rail_curve, 0.0f, 1.0f) * 110.0f * scale * s_,
        0.0f, std::max(0.0f, room));
    const auto bend = [curve, curve_dir](float t) {
      const float u = std::clamp(t, 0.0f, 1.0f) * 2.0f - 1.0f;
      return curve_dir * curve * (1.0f - u * u);
    };
    if (active) {
      const float target =
          horizontal ? x0 + v.rail_at * step : y0 + v.rail_at * step;
      rail_y_ = K::Approach(rail_y_, target, dt, 0.05f, 0.05f);
      const float t =
          n > 1 ? (horizontal ? (rail_y_ - x0) / (step * (n - 1))
                              : (rail_y_ - y0) / (step * (n - 1)))
                : 0.5f;
      const float perp = base + bend(t);
      const K::Box disc_box = horizontal
                                  ? K::Box{rail_y_ - disc / 2,
                                           perp - disc / 2, disc, disc}
                                  : K::Box{perp - disc / 2,
                                           rail_y_ - disc / 2, disc, disc};
      if (focused)
        spot = {62, disc_box, disc / 2};
      b.Geometry(disc_, disc_box);
    }
    const K::Rgb active_ink = K::kDarkInk;
    const K::Rgb idle_ink = K::kWhite;
    disc_a_ = K::Approach(disc_a_, active ? 1.0f : 0.0f, dt, 0.09f);
    const float halo_side = (kRailDisc + kRailHalo) * scale * s_;
    const float border_side = (kRailDisc + kRailBorder) * scale * s_;
    const float halo_axis = rail_y_;
    const float halo_t =
        n > 1 ? (horizontal ? (rail_y_ - x0) / (step * (n - 1))
                            : (rail_y_ - y0) / (step * (n - 1)))
              : 0.5f;
    const float halo_perp = base + bend(halo_t);
    const float halo_x = horizontal ? halo_axis : halo_perp;
    const float halo_y = horizontal ? halo_perp : halo_axis;
    const float halo_a =
        disc_a_ * std::clamp(0.22f + 0.12f * pulse + 0.28f * flash, 0.0f, 1.0f);
    const float border_a =
        disc_a_ * std::clamp(0.82f + 0.18f * pulse + 0.20f * flash, 0.0f, 1.0f);
    b.Geometry(rail_halo_, {halo_x - halo_side / 2, halo_y - halo_side / 2,
                            halo_side, halo_side});
    b.Tint(rail_halo_, halo, 1);
    b.Alpha(rail_halo_, halo_a);
    b.Show(rail_halo_, disc_a_ > 0);
    b.Geometry(rail_border_, {halo_x - border_side / 2,
                              halo_y - border_side / 2, border_side,
                              border_side});
    b.Tint(rail_border_, mix(halo, K::kWhite, 0.15f), 1);
    b.Alpha(rail_border_, border_a);
    b.Show(rail_border_, disc_a_ > 0);
    b.Tint(disc_, K::kWhite, 1);
    b.Alpha(disc_, disc_a_);
    b.Show(disc_, disc_a_ > 0);
    const float icon = kRailIcon * scale * s_;
    for (int i = 0; i < kRailMax; ++i) {
      b.Show(rail_[i], i < n);
      if (i >= n)
        continue;
      const bool lit = i == v.rail_at;
      rail_a_[i] = K::Approach(rail_a_[i],
                               lit ? 1.0f : focused ? 0.62f : 0.38f, dt, 0.09f);
      rail_ink_[i] = K::Approach(rail_ink_[i], lit ? 0.0f : 1.0f, dt, 0.08f);
      const float t = n > 1 ? static_cast<float>(i) / (n - 1) : 0.5f;
      const float perp = base + bend(t);
      const K::Box icon_box =
          horizontal
              ? K::Box{x0 + i * step - icon / 2, perp - icon / 2, icon, icon}
              : K::Box{perp - icon / 2, y0 + i * step - icon / 2, icon, icon};
      b.Picture(rail_[i], v.rail[static_cast<size_t>(i)]);
      b.Geometry(rail_[i], icon_box);
      b.Tint(rail_[i], mix(active_ink, idle_ink, rail_ink_[i]), 1);
      b.Alpha(rail_[i], rail_a_[i]);
    }
    return spot;
  }
  K::FocusSpot list(K::Backend &b, float dt, uint64_t now, float alpha,
                    float slide, float cx, float cy) {
    const std::vector<Row> &rows = shown_.rows;
    const size_t n = rows.size();
    const std::vector<int> heads = Headings(rows);
    std::vector<float> top(n), head_y(n, -1);
    plan_.resize(n);
    float y = 8;
    for (size_t i = 0; i < n; ++i) {
      plan_[i] = plan_of(rows[i]);
      if (heads[i] >= 0) {
        if (i > 0)
          y += 10;
        head_y[i] = y;
        y += kHeadH;
      }
      top[i] = y;
      y += plan_[i].h;
    }
    const float view = h_ - kTop - kBottom;
    const float most = std::max(0.0f, y + 8 - view);
    const int f = shown_.rail_focused || shown_.focus >= static_cast<int>(n)
                      ? -1
                      : shown_.focus;
    if (f >= 0) {
      const size_t at = static_cast<size_t>(f);
      const float lo = (head_y[at] >= 0 ? head_y[at] : top[at] - kRowH / 2) - 8;
      const float hi = top[at] + plan_[at].h + (at + 1 < n ? kRowH / 2 : 8);
      if (lo < scroll_to_)
        scroll_to_ = lo;
      if (hi > scroll_to_ + view)
        scroll_to_ = hi - view;
    }
    scroll_to_ = std::clamp(scroll_to_, 0.0f, most);
    scroll_ = K::Approach(scroll_, scroll_to_, dt, 0.06f, 0.05f);
    b.Geometry(list_, sc(slide, kTop, w_, view));
    b.Alpha(list_, alpha);
    int used_heads = 0;
    for (size_t i = 0; i < n && used_heads < kGroups; ++i) {
      if (heads[i] < 0)
        continue;
      const K::Widget label = heads_[used_heads++];
      b.Text(label, shown_.sections[heads[i]]);
      b.Geometry(label, text(kPad, head_y[i] - scroll_ + 32, w_ - 2 * kPad, 17));
      b.Show(label, head_y[i] + kHeadH > scroll_ && head_y[i] < scroll_ + view);
    }
    for (int k = used_heads; k < kGroups; ++k)
      b.Show(heads_[k], false);
    bool used[kSlots]{};
    for (size_t i = 0; i < n; ++i) {
      if (top[i] + plan_[i].h < scroll_ || top[i] > scroll_ + view)
        continue;
      const int s = static_cast<int>(i % kSlots);
      used[s] = true;
      row(b, slot_[s], i, top[i] - scroll_, static_cast<int>(i) == f, dt, now);
    }
    for (int s = 0; s < kSlots; ++s)
      if (!used[s])
        hide_slot(b, slot_[s]);
    if (f < 0) {
      b.Show(highlight_, false);
      return {};
    }
    focus_y_ = K::Approach(focus_y_, top[static_cast<size_t>(f)], dt, 0.045f, 0.05f);
    focus_h_ = K::Approach(focus_h_, plan_[static_cast<size_t>(f)].h, dt, 0.045f, 0.05f);
    const float p = std::min(1.0f, since(now, press_at_, 160));
    const float dip = press_at_ ? 0.03f * std::sin(3.14159265f * p) : 0;
    const float hw = w_ - 24, hh = focus_h_ - 6;
    const K::Box local{12 + hw * dip / 2, focus_y_ - scroll_ + 3 + hh * dip / 2,
                       hw * (1 - dip), hh * (1 - dip)};
    b.Geometry(highlight_, sc(local.x, local.y, local.w, local.h));
    b.Show(highlight_, true);
    return {1 + f % 60,
            {cx + (slide + local.x) * s_, cy + (kTop + local.y) * s_,
             local.w * s_, local.h * s_},
            10 * s_};
  }
  void row(K::Backend &b, Slot &s, size_t i, float y, bool focused, float dt,
           uint64_t now) {
    const Row &r = shown_.rows[i];
    const Plan &p = plan_[i];
    K::Widget on[19];
    int shown = 0;
    auto show = [&](K::Widget w) { on[shown++] = w; };
    const bool line = r.kind == RowKind::Slider || r.kind == RowKind::Colour ||
                      (r.kind == RowKind::Reading && r.fraction >= 0);
    const bool live = focused && (r.kind == RowKind::Slider ||
                                  r.kind == RowKind::Colour);
    const float lh = line_h();
    const float base = y + (line ? 36 : 43);
    const float dy = (p.h - kRowH) / 2;
    const float x0 = p.x0, right = p.right;
    switch (r.kind) {
    case RowKind::Separator:
      b.Geometry(s.base, sc(kPad, y + 10, w_ - 2 * kPad, 2));
      b.Tint(s.base, c_.ink, look_.light ? 0.16f : 0.22f);
      show(s.base);
      break;
    case RowKind::Page:
      b.Geometry(s.chevron, sc(w_ - kPad - 28, y + dy + 21, 28, 28));
      show(s.chevron);
      break;
    case RowKind::Toggle:
      toggle(b, s, i, r.on, w_ - kPad - 64, y + dy, dt, now, show);
      break;
    case RowKind::Colour:
      b.Tint(s.swatch, r.swatch, 1);
      b.Geometry(s.swatch, sc(w_ - kPad - 26, y + dy + (line ? 15 : 22), 26, 26));
      show(s.swatch);
      break;
    default:
      break;
    }
    if (!r.icon.empty()) {
      b.Picture(s.icon, r.icon);
      b.Geometry(s.icon, sc(kPad, y + dy + 19, 32, 32));
      b.Tint(s.icon, r.tint_icon ? r.icon_color : c_.ink, 1);
      show(s.icon);
    }
    const float content = w_ - 2 * kPad;
    const bool value = !r.value.empty() && r.kind != RowKind::Page &&
                       r.kind != RowKind::Toggle;
    const float arrows = r.kind == RowKind::Choice ? 44 : 0;
    const float words = value ? K::TextWidth(r.value, ts_, K::kLight) : 0;
    float vw = 0;
    if (value && p.below) {
      const float vx = p.x0 + (arrows > 0 ? 22 : 0);
      const float vbase = base + p.title.size() * lh;
      const K::Widget under[2] = {s.under1, s.under2};
      for (size_t k = 0; k < p.value.size() && k < 2; ++k) {
        b.Text(under[k], p.value[k]);
        b.Geometry(under[k], text(vx, vbase + k * lh, w_ - kPad - vx - (arrows > 0 ? 22 : 0), ts_));
        show(under[k]);
      }
      if (arrows > 0) {
        const float first = std::min(w_ - kPad - vx - 22,
                                     K::TextWidth(p.value[0], ts_, K::kLight) * 1.08f);
        b.Geometry(s.lt, text(p.x0, vbase, 18, ts_));
        b.Geometry(s.gt, text(vx + first + 4, vbase, 18, ts_));
        show(s.lt);
        show(s.gt);
      }
    } else if (value) {
      const float vright = right;
      vw = std::max(right - x0 - 40 - K::TextWidth(r.title, ts_, tw_),
                    words + 8 + arrows);
      const float vbase = base;
      float vr = vright;
      if (arrows > 0) {
        vr = vright - 22;
        const float tw = std::min(vw - 44, words * 1.08f);
        b.Geometry(s.gt, text(vright - 18, vbase, 18, ts_));
        b.Geometry(s.lt, text(vr - tw - 22, vbase, 18, ts_));
        show(s.gt);
        show(s.lt);
      }
      const float fit = vw - arrows - 4;
      const bool scroll = focused && words > fit;
      const int trim = scroll ? K::kMarquee : K::kEllipsis;
      if (s.trim != trim) {
        s.trim = trim;
        b.SetTrim(s.value, trim);
      }
      if (s.long_value != r.value || std::fabs(s.short_width - fit) > 0.5f) {
        s.long_value = r.value;
        s.short_width = fit;
        s.short_value = MiddleEllipsis(r.value, fit * 0.85f, ts_, K::kLight);
      }
      b.Text(s.value, scroll ? r.value : s.short_value);
      const float vl = vright - vw + arrows / 2;
      b.Geometry(s.value, text(vl, vbase, vr - vl, ts_));
      show(s.value);
    }
    const float title_w = std::max(40.0f, right - (vw > 0 ? vw + 16 : 0) - x0);
    const K::Widget lines[3] = {s.title, s.title2, s.title3};
    for (size_t k = 0; k < p.title.size() && k < 3; ++k) {
      b.Text(lines[k], p.title[k]);
      b.Geometry(lines[k], text(x0, base + k * lh, title_w, ts_));
      show(lines[k]);
    }
    if (line) {
      float &f = fill_[i];
      f = K::Approach(f, std::clamp(r.fraction, 0.0f, 1.0f), dt, 0.05f, 0.001f);
      const float h = live ? 6 : 4,
                  ly = y + 54 + (p.lines - 1) * lh - (h - 4) / 2, lw = content;
      b.Geometry(s.base, sc(kPad, ly, lw, h));
      b.Tint(s.base, look_.light ? c_.ink : K::kWhite, c_.line_base);
      b.Geometry(s.fill, sc(kPad, ly, std::max(0.1f, lw * f), h));
      b.Tint(s.fill, live ? accent_ : c_.line_fill, 1);
      show(s.base);
      show(s.fill);
      if (live) {
        const float tx = kPad + lw * f, ty = ly + h / 2;
        b.Geometry(s.thumb, sc(tx - 9, ty - 9, 18, 18));
        b.Geometry(s.ring, sc(tx - 15, ty - 15, 30, 30));
        show(s.thumb);
        show(s.ring);
      }
    }
    for (K::Widget w : widgets(s))
      b.Show(w, std::find(on, on + shown, w) != on + shown);
  }
  template <typename Add>
  void toggle(K::Backend &b, Slot &s, size_t i, bool on, float tx, float y,
              float dt, uint64_t now, Add &show) {
    namespace TS = AniketosTheme::ToggleStyles;
    if (switch_style_ && s.piece_fill.size() == switch_style_->pieces.size()) {
      if (switch_on_[i] != static_cast<int>(on)) {
        switch_at_[i] = switch_on_[i] < 0 ? 0 : now;
        switch_on_[i] = on;
      }
      const float elapsed =
          switch_at_[i] ? static_cast<float>(now - switch_at_[i]) / 1e6f : 0;
      const bool settled = !switch_at_[i] || elapsed >= TS::longest(*switch_style_);
      b.Geometry(s.styled, sc(tx, y + 19, 64, 32));
      show(s.styled);
      for (size_t k = 0; k < s.piece_fill.size(); ++k) {
        const TS::Shape at =
            TS::ShapeOf(*switch_style_, switch_style_->pieces[k], on, elapsed, settled);
        const K::Box box = sc(at.x, at.y, std::max(at.w, 0.01f), std::max(at.h, 0.01f));
        b.Geometry(s.piece_fill[k], box);
        b.Tint(s.piece_fill[k], {at.fill[0], at.fill[1], at.fill[2]}, at.fill[3]);
        b.Alpha(s.piece_fill[k], at.opacity);
        b.Show(s.piece_fill[k], at.w > 0 && at.h > 0 && at.fill[3] > 0);
        if (s.piece_border[k] != K::kNone) {
          b.Geometry(s.piece_border[k], box);
          b.Tint(s.piece_border[k], {at.border[0], at.border[1], at.border[2]},
                 at.border[3]);
          b.Alpha(s.piece_border[k], at.opacity);
          b.Show(s.piece_border[k], at.w > 0 && at.h > 0);
        }
      }
      return;
    }
    float &k = knob_[i];
    k = K::Approach(k, on ? 1.0f : 0.0f, dt, 0.05f);
    TS::NativeSwitchColors native;
    TS::ReadNativeSwitchColors(native);
    const K::Rgb base = look_.light ? c_.ink : K::kWhite;
    float track[2][4], thumb[2][4];
    const auto pick = [&base](const float src[4], bool known, float alpha,
                              float dst[4]) {
      dst[0] = known ? src[0] : base.r;
      dst[1] = known ? src[1] : base.g;
      dst[2] = known ? src[2] : base.b;
      dst[3] = known ? src[3] : alpha;
    };
    pick(native.track[0], native.track_known[0], 30.0f / 255.0f, track[0]);
    pick(native.track[1], native.track_known[1], 61.0f / 255.0f, track[1]);
    pick(native.thumb[0], native.thumb_known[0], 81.0f / 255.0f, thumb[0]);
    pick(native.thumb[1], native.thumb_known[1], 183.0f / 255.0f, thumb[1]);
    float tr[4], th[4];
    for (int c = 0; c < 4; ++c) {
      tr[c] = track[0][c] + (track[1][c] - track[0][c]) * k;
      th[c] = thumb[0][c] + (thumb[1][c] - thumb[0][c]) * k;
    }
    const float cx = tx + 16 + 32 * k, cy = y + 35;
    b.Geometry(s.track, sc(tx, y + 19, 64, 32));
    b.Tint(s.track, {tr[0], tr[1], tr[2]}, tr[3]);
    b.Geometry(s.sw_thumb, sc(cx - 13, cy - 13, 26, 26));
    b.Tint(s.sw_thumb, {th[0], th[1], th[2]}, th[3]);
    b.Geometry(s.knob, sc(cx - 24, cy - 24, 48, 48));
    for (K::Widget w : {s.track, s.sw_thumb, s.knob})
      show(w);
  }

};

}
