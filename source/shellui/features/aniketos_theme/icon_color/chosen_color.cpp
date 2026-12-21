#include "icon_color_internal.hpp"

#include "aniketos_theme/color.hpp"
#include "aniketos_theme/customization.hpp"
#include "aniketos_theme/global_theme.hpp"
#include "aniketos_theme/icon_color.hpp"
#include "aniketos_ui/monotonic_clock.hpp"

#include <algorithm>
#include <cmath>

namespace AniketosTheme::IconColor {
namespace {

uint64_t s_rainbow_start_ms = 0;
bool s_rainbow_running = false;

UIColor static_color() {
  return {std::clamp(g_settings.system_icon_color_r, 0, 255) / 255.0f,
          std::clamp(g_settings.system_icon_color_g, 0, 255) / 255.0f,
          std::clamp(g_settings.system_icon_color_b, 0, 255) / 255.0f, 1.0f,
          0};
}

}

bool feature_on() {
  return CustomizationOn() &&
         (g_settings.system_icon_color_enabled ||
          AniketosTheme::GlobalTheme::Active());
}

UIColor current_color() {
  if (AniketosTheme::GlobalTheme::Active()) {
    const RGB rgb =
        AniketosTheme::GlobalTheme::Color(AniketosUI::MonotonicMs());
    return {rgb.r, rgb.g, rgb.b, 1.0f, 0};
  }
  if (g_settings.system_icon_color_animation != 1)
    return static_color();
  const uint64_t now = AniketosUI::MonotonicMs();
  if (!s_rainbow_running) {
    s_rainbow_running = true;
    s_rainbow_start_ms = now;
  }
  const float speed =
      std::clamp(g_settings.system_icon_color_animation_speed, 25, 400) /
      100.0f;
  const float elapsed =
      static_cast<float>(now - s_rainbow_start_ms) / 1000.0f;
  const float hue = std::fmod(elapsed * 70.0f * speed, 360.0f);
  const RGB rgb = HSVToRGB({hue, 1.0f, 1.0f});
  return {rgb.r, rgb.g, rgb.b, 1.0f, 0};
}

void restart_rainbow() { s_rainbow_running = false; }

bool TokenIsIcon(const std::string &key) {
  const std::string lower = ascii_lower(key);
  return contains(lower, "icon") && !contains(lower, "background") &&
         !contains(lower, "surface") && !contains(lower, "basemat");
}

bool TintIconToken(float *r, float *g, float *b) {
  if (!r || !g || !b || !feature_on())
    return false;
  const UIColor color = current_color();
  *r = color.r;
  *g = color.g;
  *b = color.b;
  return true;
}

}
