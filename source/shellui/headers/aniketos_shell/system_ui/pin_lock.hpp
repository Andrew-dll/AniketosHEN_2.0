#pragma once

#include "ps5_settings_ui.hpp"
#include "toolbox_route.hpp"

#include <string>

namespace PinLock {

void Require(void (*then)());

bool Blocks(toolbox::Page page, bool dynamic_page);

std::string LockedPageXml(const std::string &resource);

void AppendRows(ps5ui::Group &g);

bool HandlePress(const std::string &id);

void Tick();

}
