#pragma once

#include <cstdint>

namespace AniketosShell::Input {

inline constexpr unsigned kListRepeatMs = 125;

bool Start();
bool ConsumeToggleRequest();
bool ConsumeCheatsToggleRequest();
bool IsIntercepted();
uint32_t HeldButtons();
uint32_t ConsumeButtonsDown();
uint32_t ConsumeRepeatedButtons();
void ReadLeftStick(float &x, float &y);
void SetMenuCapturing(bool capturing);
bool IsMenuCapturing();
int ActivePadHandle();

}
