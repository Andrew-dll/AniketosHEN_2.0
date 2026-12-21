#pragma once

#include "external_symbols.hpp"

namespace DevkitOverlay {
void Install();
void Tick();
void Refresh();
bool Owns(MonoObject *widget);
}
