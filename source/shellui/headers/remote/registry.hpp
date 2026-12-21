#pragma once

#include <string>

using RemoteFn = bool (*)(const std::string &args, std::string &result,
                          std::string &error_code);

void remote_register(const char *op, RemoteFn fn, bool ui_thread);
void remote_emit(const char *event, const std::string &json);
