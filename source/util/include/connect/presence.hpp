#pragma once

#include <string>

namespace web {

void presence_apply(bool enabled, int show, const std::string &hidden);
bool presence_enabled();
void presence_seen(const std::string &title_id);

}
