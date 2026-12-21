#pragma once

#include <string>

struct MonoObject;
struct MonoString;

namespace AniketosTheme::SpaceSwitcherLabels {

MonoString *Decorate(MonoObject *label, MonoString *text);
bool IsTabLabel(const std::string &text);
void UpdateFocusBounds(MonoObject *label, const std::string &text);

}
