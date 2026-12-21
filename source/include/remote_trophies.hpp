#pragma once

#include "onion_cjson.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace remote_trophies {

constexpr size_t kMaxIds = 512;
constexpr int kMaxTrophyId = 4095;

inline bool valid_set_id(std::string_view id) {
  if (id.size() != 12 || id.compare(0, 4, "NPWR") != 0 || id[9] != '_')
    return false;
  for (size_t i = 4; i < 12; ++i) {
    if (i != 9 && !(id[i] >= '0' && id[i] <= '9'))
      return false;
  }
  return true;
}

inline bool parse_unlock(const cJSON *body, bool *all, std::vector<int> *ids,
                         std::string *error) {
  const cJSON *all_item = cJSON_GetObjectItemCaseSensitive(body, "all");
  const cJSON *ids_item = cJSON_GetObjectItemCaseSensitive(body, "ids");
  *all = cJSON_IsTrue(all_item);
  ids->clear();
  if (*all == (ids_item != nullptr)) {
    *error = "Send {\"all\": true} or {\"ids\": [trophy ids]}.";
    return false;
  }
  if (*all)
    return true;
  const int count = cJSON_IsArray(ids_item) ? cJSON_GetArraySize(ids_item) : 0;
  if (count < 1 || static_cast<size_t>(count) > kMaxIds) {
    *error = "ids must list 1 to 512 trophy ids.";
    return false;
  }
  std::set<int> seen;
  for (const cJSON *item = ids_item->child; item; item = item->next) {
    const double value = cJSON_IsNumber(item) ? item->valuedouble : -1;
    if (value < 0 || value > kMaxTrophyId || value != static_cast<int>(value) ||
        !seen.insert(static_cast<int>(value)).second) {
      *error = "ids must be distinct whole numbers from 0 to 4095.";
      return false;
    }
  }
  ids->assign(seen.begin(), seen.end());
  return true;
}

template <class IsPlatinum>
inline void job_order(bool lock, std::vector<int> *ids, IsPlatinum is_platinum) {
  std::stable_partition(ids->begin(), ids->end(), [&](int id) {
    return static_cast<bool>(is_platinum(id)) == lock;
  });
}

inline long long unix_time(uint64_t tick) {
  constexpr uint64_t kEpoch = 62135596800ull * 1000000ull;
  return tick > kEpoch ? static_cast<long long>((tick - kEpoch) / 1000000ull) : 0;
}

inline const char *grade_name(int grade) {
  switch (grade) {
  case 1:
    return "platinum";
  case 2:
    return "gold";
  case 3:
    return "silver";
  case 4:
    return "bronze";
  default:
    return "unknown";
  }
}

inline std::string base64(const uint8_t *data, size_t size) {
  static const char kAlphabet[] =
      "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  std::string out;
  out.reserve((size + 2) / 3 * 4);
  for (size_t i = 0; i < size; i += 3) {
    const uint32_t n = static_cast<uint32_t>(data[i]) << 16 |
                       (i + 1 < size ? static_cast<uint32_t>(data[i + 1]) << 8 : 0) |
                       (i + 2 < size ? static_cast<uint32_t>(data[i + 2]) : 0);
    out += kAlphabet[(n >> 18) & 63];
    out += kAlphabet[(n >> 12) & 63];
    out += i + 1 < size ? kAlphabet[(n >> 6) & 63] : '=';
    out += i + 2 < size ? kAlphabet[n & 63] : '=';
  }
  return out;
}

inline bool is_png(const std::string &data) {
  return data.size() > 8 && data.compare(0, 8, "\x89PNG\r\n\x1a\n") == 0;
}

constexpr size_t kUcpHeader = 0x60;
constexpr size_t kUcpEntry = 0x40;
constexpr size_t kUcpMaxEntries = 4096;

inline uint64_t ucp_be(std::string_view bytes, size_t at, size_t count) {
  uint64_t value = 0;
  for (size_t i = 0; i < count; ++i)
    value = value << 8 | static_cast<unsigned char>(bytes[at + i]);
  return value;
}

inline size_t ucp_table_size(std::string_view head) {
  if (head.size() < kUcpHeader || ucp_be(head, 0, 4) != 0xB228C60Au ||
      ucp_be(head, 20, 4) != kUcpEntry)
    return 0;
  const uint64_t count = ucp_be(head, 16, 4);
  if (!count || count > kUcpMaxEntries)
    return 0;
  return kUcpHeader + static_cast<size_t>(count) * kUcpEntry;
}

inline bool ucp_icon(std::string_view table, uint64_t file_size, uint64_t *offset,
                     uint64_t *size) {
  const size_t end = ucp_table_size(table);
  if (!end || end > table.size())
    return false;
  bool found = false;
  for (size_t at = kUcpHeader; at < end; at += kUcpEntry) {
    std::string_view name = table.substr(at, 32);
    name = name.substr(0, name.find('\0'));
    if (name.size() < 10 || name.compare(0, 6, "icon0_") != 0 ||
        name.compare(name.size() - 4, 4, ".png") != 0)
      continue;
    const uint64_t icon_offset = ucp_be(table, at + 32, 8);
    const uint64_t icon_size = ucp_be(table, at + 40, 8);
    if (!icon_size || icon_offset > file_size || icon_size > file_size - icon_offset)
      continue;
    const bool english = name == "icon0_en-US.png";
    if (!found || english) {
      *offset = icon_offset;
      *size = icon_size;
      found = true;
    }
    if (english)
      break;
  }
  return found;
}

}
