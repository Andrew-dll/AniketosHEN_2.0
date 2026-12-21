#pragma once

#include "aniketos_theme/theme_config.hpp"

namespace AniketosTheme {

struct AnimationFrame {
  RGB base{};
  RGB glow{};
};

AnimationFrame EvaluateAnimation(const ThemeConfig &config,
                                 float elapsed_seconds);

}
