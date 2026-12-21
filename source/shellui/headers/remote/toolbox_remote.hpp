#pragma once

#include "onpress.hpp"

#include <string>

void toolbox_remote_register();
bool toolbox_remote_pressing();
void toolbox_remote_open(const std::string &file);
void toolbox_remote_back(int pages);

OnPressResult toolbox_remote_press(const std::string &resource,
                                   const std::string &id,
                                   const std::string &value,
                                   const std::string &title);
