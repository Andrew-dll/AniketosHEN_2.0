#pragma once

#include <cstdint>

namespace OskGlyphs {

void Install();
void Tick();
bool HasGlyph(uint32_t codepoint);

}
