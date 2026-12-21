#pragma once

#include <string>

namespace bt_audio {

void apply(bool enabled, int adapter);

std::string status_json();

bool command(const std::string &name, const std::string &argument);

void shutdown(int wait_ms);

}
