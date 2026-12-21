#pragma once

#include <string>

namespace SprxGameMenu {

constexpr const char kMenuUri[] = "OnionHEN?SprxPlugins";

void Request(const std::string &title_id);
void Tick();

}
