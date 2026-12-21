#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "external_symbols.hpp"

namespace SystemDialogs {

struct MenuEntry {
  std::string title;
  std::string icon;
  bool is_switch = false;
  bool value = false;
  std::vector<MenuEntry> children;
  std::string id;
  std::string header;
  bool enabled = true;
};

void Install(MonoImage *pui);
bool PopupMenuAvailable();
bool ShowPopupMenu(const std::vector<MenuEntry> &entries,
                   const std::string &header, std::string *failure = nullptr,
                   MonoObject *scene = nullptr, bool stay_open = false,
                   int focus = 0);
uint32_t PopupMenuSerial();
bool PopupMenuOpen();
bool PopupMenuDismissed();
void ClosePopupMenu();
bool PollPopupMenu(int *index);
bool PollPopupSubmenu(std::string *id);
bool PopupMenuSwitchValue(int index, bool *value);
void SetPopupMenuSwitch(int index, bool value);
void SetPopupMenuEntryIcon(int index, const std::string &icon);

}
