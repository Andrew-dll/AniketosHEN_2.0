#pragma once

#include <aniketos/payload_catalog_policy.hpp>
#include <aniketos/payload_config.h>
#include <aniketos/payload_identity.h>
#include <aniketos/plugin_folder.hpp>

#include "remote_apps.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace web::payload_rules {

constexpr uint64_t kMaxUpload = 64ull * 1024ull * 1024ull;
constexpr uint64_t kMaxModule = 16ull * 1024ull * 1024ull;
constexpr size_t kHeaderBytes = 20;

inline bool valid_id(std::string_view id) {
  if (id.size() != ANIKETOS_PAYLOAD_IDENTITY_SIZE - 1 || id[0] != 'p')
    return false;
  return std::all_of(id.begin() + 1, id.end(), [](char c) {
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
  });
}

inline int priority_for_rank(size_t rank) {
  constexpr int kMaxPriority = ANIKETOS_PAYLOAD_PRIORITY_MAX;
  if (rank > static_cast<size_t>(kMaxPriority / 10))
    return 0;
  return kMaxPriority - static_cast<int>(rank) * 10;
}

inline bool valid_order(const std::vector<std::string> &ids,
                        const std::vector<std::string> &enabled) {
  if (ids.size() != enabled.size())
    return false;
  std::vector<std::string> sorted_ids = ids;
  std::vector<std::string> sorted_enabled = enabled;
  std::sort(sorted_ids.begin(), sorted_ids.end());
  std::sort(sorted_enabled.begin(), sorted_enabled.end());
  return std::adjacent_find(sorted_ids.begin(), sorted_ids.end()) == sorted_ids.end() &&
         sorted_ids == sorted_enabled;
}

inline std::vector<std::string> order_with(std::vector<std::string> enabled,
                                           const std::string &id) {
  enabled.erase(std::remove(enabled.begin(), enabled.end(), id), enabled.end());
  enabled.push_back(id);
  return enabled;
}

inline bool valid_delay(long seconds) {
  return seconds >= 0 && seconds <= ANIKETOS_PAYLOAD_DELAY_MAX;
}

inline int hex_value(char c) {
  if (c >= '0' && c <= '9')
    return c - '0';
  if (c >= 'a' && c <= 'f')
    return c - 'a' + 10;
  if (c >= 'A' && c <= 'F')
    return c - 'A' + 10;
  return -1;
}

inline std::string decoded_file_name(std::string_view raw) {
  std::string name;
  name.reserve(raw.size());
  for (size_t i = 0; i < raw.size(); ++i) {
    if (raw[i] == '%' && i + 2 < raw.size()) {
      const int hi = hex_value(raw[i + 1]);
      const int lo = hex_value(raw[i + 2]);
      if (hi >= 0 && lo >= 0) {
        name.push_back(static_cast<char>(hi * 16 + lo));
        i += 2;
        continue;
      }
    }
    name.push_back(raw[i]);
  }
  const size_t slash = name.find_last_of("/\\");
  if (slash != std::string::npos)
    name.erase(0, slash + 1);
  return name;
}

inline std::string upload_name(std::string_view raw) {
  const std::string name = decoded_file_name(raw);
  if (name.size() < 5 || name.size() > aniketos::payload_catalog::kMaxNameLength ||
      aniketos::payload_catalog::ascii_lower(name.substr(name.size() - 4)) != ".elf")
    return {};
  const std::string stem = name.substr(0, name.size() - 4);
  if (aniketos::payload_catalog::trim(stem).empty())
    return {};
  const std::string slug = aniketos::payload_catalog::slug(stem);
  if (valid_id(slug) || !aniketos::payload_catalog::autostart_allowed(slug))
    return {};
  return slug + ".elf";
}

inline std::string module_name(std::string_view raw) {
  const std::string name = decoded_file_name(raw);
  aniketos::pluginloader::Kind kind{};
  if (name.size() > 128 || !aniketos::pluginloader::plugin_kind(name, &kind) ||
      (kind == aniketos::pluginloader::Kind::Elf &&
       !aniketos::payload_catalog::autostart_allowed(name)))
    return {};
  return name;
}

inline uint64_t module_max_size(std::string_view name) {
  aniketos::pluginloader::Kind kind{};
  return aniketos::pluginloader::plugin_kind(name, &kind) &&
                 kind == aniketos::pluginloader::Kind::Elf
             ? kMaxUpload
             : kMaxModule;
}

inline std::string title_folder(std::string_view raw) {
  std::string title(raw);
  for (char &c : title)
    if (c >= 'a' && c <= 'z')
      c = static_cast<char>(c - 'a' + 'A');
  if (title.empty() || title == "ALL")
    return std::string(aniketos::pluginloader::kAllFolder);
  return remote_apps::valid_title_id(title) ? title : std::string();
}

inline const char *elf_header_error(const uint8_t *h, size_t n) {
  if (n < kHeaderBytes || !aniketos::payload_catalog::has_elf_header(h, n))
    return "not_elf64";
  if ((h[18] | (h[19] << 8)) != 0x3E)
    return "not_x86_64";
  return nullptr;
}

class TagScanner {
public:
  explicit TagScanner(std::string tag) : tag_(std::move(tag)) {}

  bool feed(const void *data, size_t n) {
    if (found_ || tag_.empty() || n == 0)
      return found_;
    carry_.append(static_cast<const char *>(data), n);
    found_ = carry_.find(tag_) != std::string::npos;
    if (carry_.size() >= tag_.size())
      carry_.erase(0, carry_.size() - (tag_.size() - 1));
    return found_;
  }

  bool found() const { return found_; }

private:
  std::string tag_;
  std::string carry_;
  bool found_ = false;
};

inline uint64_t tail_offset(uint64_t size, uint64_t max) {
  return size > max ? size - max : 0;
}

}
