/* Ported and adapted from Kabuki (https://github.com/stupiditytries/kabuki-ps5,
 * src/ui/native_layout.hpp), Copyright (C) stupiditytries, GPL-3.0-or-later.
 */
#pragma once

#include "aniketos_ui/kit/kit.hpp"

#include <cstdint>
#include <vector>

namespace AniketosUI::Kit {

void SkinSize(Skin kind, float w, float h, float px_per_unit, int &pw, int &ph);
std::vector<unsigned char> SkinPixels(Skin kind, float w, float h, float radius,
                                      int pw, int ph);
uint64_t SkinKey(Skin kind, int pw, int ph, float radius);
Rgb RingColour(float degrees);

}
