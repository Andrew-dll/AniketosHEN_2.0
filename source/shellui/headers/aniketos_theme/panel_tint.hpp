#pragma once

#include <string>

struct MonoImage;
struct MonoObject;

namespace AniketosTheme::PanelTint {

void Install(MonoImage *pui);

void ApplyFocusHierarchy(MonoObject *focus_layer, const std::string &test_id);

void Tick();

}
