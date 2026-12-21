#pragma once

#include "external_symbols.hpp"

#include <string>

namespace GameOptionsMenu {

struct Entry {
  MonoObject *inst;
  MonoObject *array;
  const std::string &id;
  MonoString *action_url;
  MonoString *action_id;
  MonoObject *sub_menu;
  bool enable;
};

void OnEntry(const Entry &entry);
void OnEntryOptionsOff(const Entry &entry);

}
