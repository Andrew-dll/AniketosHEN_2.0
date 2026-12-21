/*
Copyright (C) 2026 ItsJokerZz

This program is free software; you can redistribute it and/or modify it
under the terms of the GNU General Public License as published by the
Free Software Foundation; either version 3, or (at your option) any
later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program; see the file COPYING. If not, see
<http://www.gnu.org/licenses/>.
*/

#include "aniketos_backend/aniketos_backend_compat.hpp"
#include "aniketos_backend/aniketos_plugin_rules.hpp"

#include <cstddef>
#include <string>
#include <vector>

namespace aniketos::daemon::backend {
namespace {

void strip_utf8_bom(std::string &line) {
  if (line.size() >= 3 &&
      static_cast<unsigned char>(line[0]) == 0xEF &&
      static_cast<unsigned char>(line[1]) == 0xBB &&
      static_cast<unsigned char>(line[2]) == 0xBF)
    line.erase(0, 3);
}

bool autoload_requested(const std::string &options) {
  bool enabled = false;
  size_t start = 0;

  while (start < options.size()) {
    size_t end = options.find_first_of("&;", start);
    if (end == std::string::npos)
      end = options.size();

    const std::string option = options.substr(start, end - start);
    start = end + 1;

    const size_t equals = option.find('=');
    const std::string name =
        equals == std::string::npos ? option : option.substr(0, equals);

    if (lower_text(name) != "autoload")
      continue;

    const std::string value =
        equals == std::string::npos ? std::string{}
                                    : lower_text(option.substr(equals + 1));
    enabled = value.empty() || value == "1" || value == "true" ||
              value == "yes" || value == "on" || value == "enable" ||
              value == "enabled";
  }

  return enabled;
}

bool parse_section_title(const std::string &line, std::string &title) {
  const size_t close = line.find(']');
  if (close == std::string::npos)
    return false;

  title = upper_text(trim_text(line.substr(1, close - 1)));
  return true;
}

plugin_binding &binding_for(std::vector<plugin_binding> &bindings,
                            const std::string &path) {
  for (plugin_binding &binding : bindings) {
    if (binding.path == path)
      return binding;
  }

  bindings.push_back({path, {}});
  return bindings.back();
}

void add_rule(std::vector<plugin_binding> &bindings, const std::string &path,
              const std::string &title, bool autoload) {
  plugin_binding &binding = binding_for(bindings, path);

  for (plugin_rule &rule : binding.rules) {
    if (rule.title == title) {
      rule.autoload = rule.autoload || autoload;
      return;
    }
  }

  binding.rules.push_back({title, autoload});
}

}

bool plugins_ini_uses_aniketos_rules() {
  const std::string text = read_text_file(kPluginsIniPath);
  if (text.find("AniketosHEN title rules") != std::string::npos ||
      text.find("AniketosHEN plugin rules") != std::string::npos)
    return true;

  size_t start = 0;
  while (start < text.size()) {
    size_t end = text.find('\n', start);
    if (end == std::string::npos)
      end = text.size();

    std::string line = text.substr(start, end - start);
    start = end + 1;

    strip_utf8_bom(line);
    line = ini_line(line);
    if (line.empty() || line.front() == ';' || line.front() == '#')
      continue;

    if (line.front() == '[') {
      const size_t close = line.find(']');
      if (close != std::string::npos &&
          trim_text(line.substr(1, close - 1)) == kPluginEveryTitle)
        return true;
      continue;
    }
    if (line.find('?') != std::string::npos)
      return true;
  }

  return false;
}

void init_plugins_ini() {
  if (path_exists(kPluginsIniPath))
    return;

  const std::string content = plugins_ini_template();
  (void)write_asset(kPluginsIniPath,
                    reinterpret_cast<const uint8_t *>(content.data()),
                    content.size());
}

std::vector<plugin_binding> plugin_bindings() {
  std::vector<plugin_binding> bindings;

  init_plugins_ini();

  const std::string text = read_text_file(kPluginsIniPath);
  std::vector<std::string> sections;
  bool sections_have_paths = false;
  size_t start = 0;

  while (start < text.size()) {
    size_t end = text.find('\n', start);
    if (end == std::string::npos)
      end = text.size();

    std::string line = text.substr(start, end - start);
    start = end + 1;

    strip_utf8_bom(line);
    line = trim_text(line);
    if (line.empty() || line.front() == ';' || line.front() == '#')
      continue;

    if (line.front() == '[') {
      std::string section;
      if (!parse_section_title(line, section))
        continue;

      if (sections_have_paths) {
        sections.clear();
        sections_have_paths = false;
      }
      sections.push_back(section);
      continue;
    }

    line = ini_line(line);
    if (line.empty())
      continue;

    bool autoload = false;
    const size_t query = line.find('?');
    if (query != std::string::npos) {
      autoload = autoload_requested(line.substr(query + 1));
      line = trim_text(line.substr(0, query));
    }
    if (line.empty())
      continue;

    if (sections.empty())
      add_rule(bindings, line, kPluginEveryTitle, autoload);
    for (const std::string &section : sections)
      add_rule(bindings, line, section, autoload);
    sections_have_paths = true;
  }

  return bindings;
}

bool plugin_auto(const plugin_binding *binding, const std::string &title_id) {
  if (!binding)
    return false;

  for (const plugin_rule &rule : binding->rules) {
    if (rule.autoload &&
        (rule.title == kPluginEveryTitle || rule.title == title_id))
      return true;
  }

  return false;
}

}
