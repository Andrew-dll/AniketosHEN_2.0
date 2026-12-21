#pragma once

#include "external_symbols.hpp"

#include <cstdint>

namespace AniketosShell::CheatsMenu {

bool Tick(bool toggle_requested, uint32_t buttons_down,
          uint32_t buttons_repeated);
void OpenFromControlCenter(MonoObject *scene);
void Close();
bool GameHasFocus();

}
