#pragma once

#include "external_symbols.hpp"

#include <string>
#include <vector>

namespace GameIcons {
bool Load(MonoObject *box, MonoString *uri, MonoObject *action,
          MonoObject *option, bool set_image);
void Tick();
std::string ScriptConfig();
struct GameEntry {
  std::string id;
  std::string name;
  std::string icon;
  bool custom = false;
};
struct IconFile {
  std::string name;
  std::string path;
};
std::vector<GameEntry> Games(bool refresh);
std::vector<IconFile> IconFiles(bool refresh);
std::string TitleIconPath(const std::string &title_id);
bool SetGameIcon(const std::string &title_id, const std::string &file_name);
bool RemoveGameIcon(const std::string &title_id);
}
