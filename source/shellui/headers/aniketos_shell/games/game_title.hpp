#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string>

namespace AniketosShell::GameTitle {

inline std::string SfoString(const std::string &d, const char *key) {
  const auto read_u32 = [&d](size_t at) -> uint32_t {
    if (at > d.size() || d.size() - at < 4)
      return 0;
    return static_cast<uint32_t>(static_cast<uint8_t>(d[at])) |
           (static_cast<uint32_t>(static_cast<uint8_t>(d[at + 1])) << 8) |
           (static_cast<uint32_t>(static_cast<uint8_t>(d[at + 2])) << 16) |
           (static_cast<uint32_t>(static_cast<uint8_t>(d[at + 3])) << 24);
  };
  if (!key || d.size() < 20 || d.compare(0, 4, "\0PSF", 4) != 0)
    return {};
  const std::string wanted(key, std::strlen(key) + 1);
  const uint32_t key_table = read_u32(8);
  const uint32_t data_table = read_u32(12);
  const uint32_t entry_count = read_u32(16);
  if (key_table > d.size() || data_table > d.size())
    return {};
  const size_t entry_limit = (d.size() - 20) / 16;
  const size_t entries =
      entry_count < entry_limit ? entry_count : entry_limit;
  for (size_t i = 0; i < entries; ++i) {
    const size_t entry = 20 + i * 16;
    const size_t key_offset = read_u32(entry) & 0xffffu;
    if (key_offset > d.size() - key_table ||
        wanted.size() > d.size() - key_table - key_offset)
      continue;
    const size_t key_at = static_cast<size_t>(key_table) + key_offset;
    if (d.compare(key_at, wanted.size(), wanted) != 0)
      continue;
    const uint32_t value_len = read_u32(entry + 4);
    const size_t value_offset = read_u32(entry + 12);
    if (value_len == 0 || value_offset > d.size() - data_table)
      return {};
    const size_t value_at = static_cast<size_t>(data_table) + value_offset;
    if (value_at >= d.size() ||
        static_cast<size_t>(value_len) > d.size() - value_at)
      return {};
    const char *begin = d.data() + value_at;
    const char *nul =
        static_cast<const char *>(std::memchr(begin, '\0', value_len));
    return std::string(begin, nul ? static_cast<size_t>(nul - begin)
                                  : static_cast<size_t>(value_len));
  }
  return {};
}

inline long JsonCategoryType(const std::string &json) {
  size_t at = json.find("\"applicationCategoryType\"");
  if (at == std::string::npos)
    return -1;
  at = json.find(':', at);
  if (at == std::string::npos)
    return -1;
  const char *begin = json.c_str() + at + 1;
  char *end = nullptr;
  const long value = std::strtol(begin, &end, 10);
  return end == begin ? -1 : value;
}

inline bool IsGame(const std::string &id, const std::string &param_json,
                   const std::string &param_sfo) {
  if (id.compare(0, 4, "PPSA") == 0) {
    const long type = JsonCategoryType(param_json);
    return type == -1 || type == 0;
  }
  if (id.compare(0, 4, "CUSA") == 0) {
    const std::string category = SfoString(param_sfo, "CATEGORY");
    return category.empty() || category == "gd" || category == "gp" ||
           category == "gdo" || category == "gpo";
  }
  return false;
}

}
