/* Copyright (C) 2026 AniketosHEN */
#pragma once

#include <string>

namespace kbm_toolbox {

void generate_xml(std::string &xml, const std::string &resource_name);
bool control_value(const std::string &id, std::string &out);
void Tick();

}
