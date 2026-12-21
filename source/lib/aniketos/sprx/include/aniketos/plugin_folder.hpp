/* Copyright (C) 2026 AniketosHEN */

#pragma once

#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace aniketos::pluginloader {

inline constexpr std::string_view kAllFolder = "all";

enum class Kind { Sprx, Prx, Elf };
const char *kind_name(Kind kind) noexcept;

bool plugin_kind(std::string_view file_name, Kind *out);
bool valid_title(std::string_view title) noexcept;

struct Plugin {
  std::string name;
  std::string path;
  Kind kind = Kind::Sprx;
  bool enabled = true;
  bool all_games() const { return name.starts_with("all/"); }
};

struct Config {
  bool load_on_startup = true;
  std::vector<std::string> disabled;
};

Config parse_config(std::string_view text);
std::string serialize_config(const Config &config);
Config load_config(const std::string &root, std::string_view title);
bool save_config(const std::string &root, std::string_view title,
                 const Config &config);

std::vector<Plugin> list(const std::string &root, std::string_view title,
                         const Config &config);

using Status = std::map<std::string, std::string>;
Status load_status(const std::string &root, std::string_view title);
bool save_status(const std::string &root, std::string_view title,
                 const Status &status);

}
