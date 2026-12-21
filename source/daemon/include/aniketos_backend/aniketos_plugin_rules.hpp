/* Copyright (C) 2026 AniketosHEN
 *
 * Adapted from nexHEN common/source/plugin_bindings.cpp
 * (Copyright (C) 2026 ItsJokerZz, GPL-3.0-or-later).
 */
#pragma once

#include <string>
#include <vector>

namespace aniketos::daemon::backend {

inline constexpr const char *kPluginEveryTitle = "DEFAULT";

struct plugin_rule {
  std::string title;
  bool autoload;
};

struct plugin_binding {
  std::string path;
  std::vector<plugin_rule> rules;
};

bool plugins_ini_uses_aniketos_rules();
void init_plugins_ini();
std::vector<plugin_binding> plugin_bindings();
bool plugin_auto(const plugin_binding *binding, const std::string &title_id);

}
