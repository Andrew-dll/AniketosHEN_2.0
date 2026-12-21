#pragma once

#include <aniketos/distribution.h>

#include <string>
#include <vector>

namespace AniketosTheme::CustomFont {

constexpr const char *kDirectory = ANIKETOS_DIST_USER_DATA_ROOT "/fonts";

void Install();
void Tick();
int Generation();
const std::vector<std::string> &Files(bool rescan = false);

}
