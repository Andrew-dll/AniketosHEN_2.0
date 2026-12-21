#pragma once

#include "external_symbols.hpp"

#include <cstddef>
#include <string>
#include <vector>

namespace AccountAvatar {
void Install(MonoImage *pui);
const std::vector<std::string> &Files(bool rescan = false);
std::size_t Unsupported();
void Tick();
std::string SignedInUser();
void Refresh();
std::string ChosenFile();
std::string SystemPicture();
void LoadImage(MonoObject *box, const std::string &uri, MonoObject *action,
               MonoObject *option, bool set_image, bool animated);
void LoadSystemImage(MonoObject *box, const std::string &uri,
                     MonoObject *action, bool set_image);
}
