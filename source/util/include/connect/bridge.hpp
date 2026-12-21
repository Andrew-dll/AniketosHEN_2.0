#pragma once

#include <string>

namespace web {

bool bridge_call(const char *op, const std::string &args_json, std::string &result_json,
                 int timeout_ms);

bool bridge_connected();

void bridge_serve(int fd);

}
