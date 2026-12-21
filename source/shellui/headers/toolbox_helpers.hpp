/* Copyright (C) 2025 OnionHEN / LightningMods */
#pragma once

#include <aniketos/elf_name.h>

#include <cstddef>
#include <cstring>
#include <string>

namespace toolbox {

inline std::string display_path_for_ui(const std::string &path) {
  if (path == "/user")
    return {};
  if (path.rfind("/user/", 0) == 0)
    return path.substr(5);
  if (path.rfind("/usb", 0) == 0)
    return "/mnt" + path;
  return path;
}

inline bool is_payload_elf_name(const char *name) {
  if (!name || !name[0])
    return false;
  if (std::strcmp(name, ".") == 0 || std::strcmp(name, "..") == 0)
    return false;
  if (std::strstr(name, ".auto_start") != nullptr)
    return false;
  const std::size_t n = std::strlen(name);
  return aniketos_elf_name_has_suffix(name, n) &&
         aniketos_elf_name_stem_n(name, n) > 0;
}

inline bool is_legacy_payload_staging_name(const char *name) {
  if (!name || std::strlen(name) != 21 || name[0] != 'p' ||
      std::strcmp(name + 17, ".elf") != 0)
    return false;
  for (std::size_t i = 1; i < 17; ++i) {
    const char c = name[i];
    if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f')))
      return false;
  }
  return true;
}

inline bool elf_key_from_name(const char *name, char *out, std::size_t out_sz) {
  if (!name || !out || out_sz < 2)
    return false;
  const char *base = std::strrchr(name, '/');
  base = base ? base + 1 : name;
  if (!base[0] || std::strcmp(base, ".") == 0 || std::strcmp(base, "..") == 0)
    return false;
  std::size_t n = aniketos_elf_name_stem_n(base, std::strlen(base));
  if (n == 0)
    return false;
  if (n >= out_sz)
    n = out_sz - 1;
  std::memcpy(out, base, n);
  out[n] = '\0';
  return out[0] != '\0' && std::strcmp(out, ".") != 0 &&
         std::strcmp(out, "..") != 0 && std::strchr(out, '\\') == nullptr;
}

}
