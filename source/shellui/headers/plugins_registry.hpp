/* Copyright (C) 2025 OnionHEN / LightningMods */

#pragma once

#include "toolbox_route.hpp"

#include <array>
#include <cstddef>
#include <string_view>

namespace aniketos::plugins {

inline constexpr std::string_view kConfigResourcePrefix =
    toolbox::kSettingsPluginsPrefix;

struct Descriptor {
  const char *key;
  const char *toggle_id;
  const char *config_xml;
  const char *title_key;
  const char *sub_key;
};

inline constexpr std::array<Descriptor, 0> kRegistry{};

inline constexpr std::size_t kRegistrySize = kRegistry.size();

inline const Descriptor *find_by_key(std::string_view key) {
  for (const auto &d : kRegistry)
    if (key == d.key)
      return &d;
  return nullptr;
}

inline const Descriptor *find_by_toggle_id(std::string_view id) {
  for (const auto &d : kRegistry)
    if (id == d.toggle_id)
      return &d;
  return nullptr;
}

inline const Descriptor *find_by_config_xml_resource(
    std::string_view resource) {
  if (!resource.starts_with(kConfigResourcePrefix))
    return nullptr;
  const std::string_view relative =
      resource.substr(kConfigResourcePrefix.size());
  for (const auto &d : kRegistry)
    if (relative == d.config_xml)
      return &d;
  return nullptr;
}

inline constexpr std::string_view default_key() { return {}; }

}
