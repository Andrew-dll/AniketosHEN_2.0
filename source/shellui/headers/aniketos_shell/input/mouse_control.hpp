#pragma once

#include "hooked_funcs.hpp"

#include <cstdint>

namespace MouseControl {

void Tick();
void FilterPad(GamePadData &data);

using CaptureSink = void (*)(uint32_t buttons, uint32_t went_down, int wheel,
                             int tilt);
void SetCaptureSink(CaptureSink sink);

}
