#pragma once

#include "aniketos_theme/color.hpp"

#include <cstdint>

namespace AniketosTheme::GlobalTheme {

bool Active();
bool Animated();
RGB Color(uint64_t monotonic_ms);
bool OwnsLook();
bool LookAnimated();

}
