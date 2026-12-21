#pragma once

#include <string>

bool shellui_open_toolbox();

namespace BootUri {

bool Handle(const std::string &uri, bool is_top_nav, int opt);

}
