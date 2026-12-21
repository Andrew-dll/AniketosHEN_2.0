#pragma once

#include "onion_cjson.hpp"

#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>

namespace remote_apps {

inline bool valid_title_id(std::string_view id) {
  if (id.size() != 9 || id.compare(0, 4, "NPXS") == 0)
    return false;
  for (size_t i = 0; i < 4; ++i)
    if (id[i] < 'A' || id[i] > 'Z')
      return false;
  for (size_t i = 4; i < id.size(); ++i)
    if (id[i] < '0' || id[i] > '9')
      return false;
  return true;
}

inline bool sony_prefix(std::string_view id) {
  if (id.size() < 4)
    return false;
  static constexpr std::string_view kPrefixes[] = {
      "PPSA", "PPSE", "PCSA", "CUSA", "CUSB", "CUSC", "PCAS",
      "PCJS", "PCKS", "PLAS", "PLJM", "PLJS", "PLKS"};
  const std::string_view prefix = id.substr(0, 4);
  for (const std::string_view candidate : kPrefixes)
    if (prefix == candidate)
      return true;
  return false;
}

inline cJSON *sfo_json(const std::string &data) {
  constexpr size_t kHeaderSize = 20;
  constexpr size_t kEntrySize = 16;
  const auto *const bytes = reinterpret_cast<const uint8_t *>(data.data());
  const auto read_u16 = [bytes](size_t offset) -> uint16_t {
    return static_cast<uint16_t>(bytes[offset] | bytes[offset + 1] << 8);
  };
  const auto read_u32 = [bytes](size_t offset) -> uint32_t {
    return static_cast<uint32_t>(bytes[offset]) |
           static_cast<uint32_t>(bytes[offset + 1]) << 8 |
           static_cast<uint32_t>(bytes[offset + 2]) << 16 |
           static_cast<uint32_t>(bytes[offset + 3]) << 24;
  };
  if (data.size() < kHeaderSize || data.compare(0, 4, "\0PSF", 4) != 0)
    return nullptr;
  const uint32_t keys_offset = read_u32(8);
  const uint32_t data_offset = read_u32(12);
  const uint32_t count = read_u32(16);
  const size_t max_entries = (data.size() - kHeaderSize) / kEntrySize;
  const size_t entry_count =
      static_cast<size_t>(count) < max_entries ? static_cast<size_t>(count) : max_entries;
  cJSON *out = cJSON_CreateObject();
  const char *const text = data.c_str();
  for (size_t i = 0; i < entry_count; ++i) {
    const size_t entry = kHeaderSize + i * kEntrySize;
    const uint64_t key_offset = static_cast<uint64_t>(keys_offset) + read_u16(entry);
    const uint64_t value_offset = static_cast<uint64_t>(data_offset) + read_u32(entry + 12);
    const uint64_t value_length = read_u32(entry + 4);
    if (key_offset >= data.size() || value_offset > data.size() ||
        value_length > data.size() - value_offset)
      continue;
    const std::string key(text + key_offset, strnlen(text + key_offset, data.size() - key_offset));
    if (key.empty() || onion_cjson::item(out, key.c_str()))
      continue;
    if (read_u16(entry + 2) == 0x0404 && value_length == 4)
      cJSON_AddNumberToObject(out, key.c_str(), read_u32(static_cast<size_t>(value_offset)));
    else
      cJSON_AddStringToObject(
          out, key.c_str(),
          std::string(text + value_offset,
                      strnlen(text + value_offset, static_cast<size_t>(value_length)))
              .c_str());
  }
  return out;
}

inline cJSON *param_json(std::string text) {
  if (text.size() >= 3 && text.compare(0, 3, "\xEF\xBB\xBF") == 0)
    text.erase(0, 3);
  while (!text.empty() &&
         (text.back() == '\0' || text.back() == ' ' || text.back() == '\n' || text.back() == '\r'))
    text.pop_back();
  cJSON *root = onion_cjson::parse_exact(text.data(), text.size());
  if (cJSON_IsObject(root))
    return root;
  cJSON_Delete(root);
  return nullptr;
}

struct Meta {
  std::string title;
  std::string content_id;
  std::string version;
  std::string platform;
  std::string category;
};

inline Meta meta_from_sfo(const std::string &id, const cJSON *sfo) {
  Meta meta;
  meta.platform = "ps4";
  meta.title = onion_cjson::string_item(sfo, "TITLE", "");
  meta.content_id = onion_cjson::string_item(sfo, "CONTENT_ID", "");
  meta.version = onion_cjson::string_item(sfo, "APP_VER", "");
  if (meta.version.empty())
    meta.version = onion_cjson::string_item(sfo, "VERSION", "");
  const std::string category = onion_cjson::string_item(sfo, "CATEGORY", "");
  const bool is_game =
      category.empty() || category == "gd" || category == "gp" || category == "gdo" ||
      category == "gpo";
  meta.category = !sony_prefix(id) ? "homebrew" : is_game ? "game" : "app";
  if (meta.title.empty())
    meta.title = id;
  return meta;
}

inline Meta meta_from_param(const std::string &id, const cJSON *param) {
  Meta meta;
  meta.platform = "ps5";
  const cJSON *localized = onion_cjson::item(param, "localizedParameters");
  const char *language = onion_cjson::string_item(localized, "defaultLanguage", "en-US");
  meta.title = onion_cjson::string_item(onion_cjson::item(localized, language), "titleName", "");
  if (meta.title.empty())
    meta.title = onion_cjson::string_item(onion_cjson::item(localized, "en-US"), "titleName", "");
  meta.content_id = onion_cjson::string_item(param, "contentId", "");
  meta.version = onion_cjson::string_item(param, "contentVersion", "");
  if (meta.version.empty())
    meta.version = onion_cjson::string_item(param, "masterVersion", "");
  const cJSON *type = onion_cjson::item(param, "applicationCategoryType");
  const bool is_game = !cJSON_IsNumber(type) || type->valuedouble == 0;
  meta.category = !sony_prefix(id) ? "homebrew" : is_game ? "game" : "app";
  if (meta.title.empty())
    meta.title = id;
  return meta;
}

}
