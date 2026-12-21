#pragma once

#include "cheats/runtime.h"
#include "onion_cjson.hpp"
#include "remote_apps.hpp"

#include <algorithm>
#include <map>
#include <string>
#include <vector>

namespace remote_cheats {

inline int compare_versions(const std::string &a, const std::string &b) {
  size_t i = 0;
  size_t j = 0;
  for (;;) {
    if (i >= a.size() || j >= b.size() || a[i] < '0' || a[i] > '9' ||
        b[j] < '0' || b[j] > '9')
      break;
    const size_t start_a = i;
    const size_t start_b = j;
    while (i < a.size() && a[i] >= '0' && a[i] <= '9')
      ++i;
    while (j < b.size() && b[j] >= '0' && b[j] <= '9')
      ++j;
    size_t number_a = start_a;
    size_t number_b = start_b;
    while (number_a < i && a[number_a] == '0')
      ++number_a;
    while (number_b < j && b[number_b] == '0')
      ++number_b;
    const size_t length_a = i - number_a;
    const size_t length_b = j - number_b;
    if (length_a != length_b)
      return length_a < length_b ? -1 : 1;
    const int digits = a.compare(number_a, length_a, b, number_b, length_b);
    if (digits != 0)
      return digits < 0 ? -1 : 1;
    if (i == a.size() || j == b.size() || a[i] != '.' || b[j] != '.')
      break;
    ++i;
    ++j;
  }
  const int text =
      a.compare(i, std::string::npos, b, j, std::string::npos);
  return text < 0 ? -1 : text > 0 ? 1 : 0;
}

struct Title {
  std::vector<std::string> versions;
  int files = 0;
};
using Index = std::map<std::string, Title>;

inline Index index(const std::vector<std::string> &names) {
  Index out;
  for (const std::string &name : names) {
    aniketos_cheat_filename_t parts{};
    if (name.empty() || name[0] == '.' ||
        aniketos_cheat_parse_filename(name.c_str(), &parts) < 0 ||
        !remote_apps::valid_title_id(parts.title_id) || !parts.version[0])
      continue;
    Title &title = out[parts.title_id];
    ++title.files;
    if (std::find(title.versions.begin(), title.versions.end(), parts.version) ==
        title.versions.end())
      title.versions.emplace_back(parts.version);
  }
  for (auto &entry : out)
    std::sort(entry.second.versions.begin(), entry.second.versions.end(),
              [](const std::string &a, const std::string &b) {
                return compare_versions(a, b) > 0;
              });
  return out;
}

inline std::string version_token(const std::string &installed) {
  if (installed.empty() || installed == "unknown")
    return {};
  char token[ANIKETOS_CHEAT_VERSION_LEN] = {};
  aniketos_cheat_normalize_filename_token(installed.c_str(), token, sizeof(token));
  return token;
}

inline bool has_version(const Title &title, const std::string &version) {
  return !version.empty() &&
         std::find(title.versions.begin(), title.versions.end(), version) !=
             title.versions.end();
}

inline std::string pick(const Title &title, const std::string &wanted,
                        const std::string &installed) {
  if (has_version(title, wanted))
    return wanted;
  if (has_version(title, installed))
    return installed;
  return title.versions.empty() ? std::string() : title.versions.front();
}

inline cJSON *groups(const std::string &service_json, int *count) {
  *count = 0;
  onion_cjson::Root root(service_json);
  cJSON *source_groups = cJSON_DetachItemFromObjectCaseSensitive(root.get(), "groups");
  if (!cJSON_IsArray(source_groups)) {
    cJSON_Delete(source_groups);
    return nullptr;
  }
  cJSON *out = cJSON_CreateArray();
  const cJSON *group = nullptr;
  cJSON_ArrayForEach(group, source_groups) {
    cJSON *group_out = cJSON_CreateObject();
    cJSON_AddStringToObject(group_out, "format", onion_cjson::string_item(group, "format", ""));
    cJSON *authors = cJSON_AddArrayToObject(group_out, "authors");
    const cJSON *author = nullptr;
    cJSON_ArrayForEach(author, onion_cjson::item(group, "authors")) {
      if (cJSON_IsString(author) && author->valuestring[0])
        cJSON_AddItemToArray(authors, cJSON_CreateString(author->valuestring));
    }
    cJSON *cheats = cJSON_AddArrayToObject(group_out, "cheats");
    const cJSON *cheat = nullptr;
    cJSON_ArrayForEach(cheat, onion_cjson::item(group, "cheats")) {
      const char *key = onion_cjson::string_item(cheat, "key", "");
      if (!key[0])
        continue;
      cJSON *cheat_out = cJSON_CreateObject();
      cJSON_AddStringToObject(cheat_out, "key", key);
      cJSON_AddStringToObject(cheat_out, "name", onion_cjson::string_item(cheat, "name", ""));
      cJSON_AddStringToObject(cheat_out, "description",
                              onion_cjson::string_item(cheat, "description", ""));
      cJSON_AddBoolToObject(cheat_out, "enabled", onion_cjson::bool_item(cheat, "enabled"));
      cJSON_AddItemToArray(cheats, cheat_out);
      ++*count;
    }
    if (cJSON_GetArraySize(cheats) > 0)
      cJSON_AddItemToArray(out, group_out);
    else
      cJSON_Delete(group_out);
  }
  cJSON_Delete(source_groups);
  return out;
}

inline bool valid_key(const std::string &key) {
  if (key.empty() || key.size() > 1024 || std::count(key.begin(), key.end(), '|') < 2)
    return false;
  return std::none_of(key.begin(), key.end(), [](char c) {
    const auto byte = static_cast<unsigned char>(c);
    return byte < 0x20 || byte == 0x7f;
  });
}

}
