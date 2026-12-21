#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace remote_sysicons {

constexpr const char *kFontPath = "/system_ex/common_ex/font2/PS4Icon.ttf";
constexpr const char *kIconSets[] = {
    "/system_ex/vsh_asset/Sce.PlayStation.PUI_UI3.rco",
    "/system_ex/vsh_asset/ReactNative.Components.CommonAssets.rco",
};
constexpr size_t kIconSetCount = sizeof(kIconSets) / sizeof(kIconSets[0]);

constexpr size_t kMaxFont = 4u << 20;
constexpr size_t kMaxTables = 4u << 20;
constexpr size_t kMaxIcon = 1u << 20;
constexpr size_t kHeaderSize = 0x50;
constexpr size_t kMaxName = 96;

struct Span {
  uint32_t file = 0;
  uint64_t offset = 0;
  uint32_t size = 0;
};
using Index = std::map<std::string, Span, std::less<>>;

inline uint32_t u32(const unsigned char *p) {
  return static_cast<uint32_t>(p[0]) | static_cast<uint32_t>(p[1]) << 8 |
         static_cast<uint32_t>(p[2]) << 16 | static_cast<uint32_t>(p[3]) << 24;
}

inline bool valid_name(std::string_view name) {
  if (name.empty() || name.size() > kMaxName)
    return false;
  for (const char c : name)
    if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
          c == '_' || c == '@' || c == '-'))
      return false;
  return true;
}

inline size_t tables_end(const unsigned char *head, size_t size) {
  if (size < kHeaderSize || std::memcmp(head, "RCOF", 4) != 0)
    return 0;
  const uint32_t data_offset = u32(head + 0x48);
  if (data_offset < kHeaderSize || data_offset > kMaxTables)
    return 0;
  for (size_t table = 0; table < 4; ++table) {
    const uint64_t offset = u32(head + 0x08 + 8 * table);
    const uint64_t length = u32(head + 0x0C + 8 * table);
    if (offset + length > data_offset)
      return 0;
  }
  return data_offset;
}

inline void add_icons(const unsigned char *rco, size_t size, uint64_t file_size, uint32_t file,
                      Index *out) {
  const size_t tables_size = tables_end(rco, size);
  if (!tables_size || tables_size > size)
    return;
  const uint32_t tree = u32(rco + 0x08);
  const uint32_t tree_size = u32(rco + 0x0C);
  const uint32_t names = u32(rco + 0x10);
  const uint32_t names_size = u32(rco + 0x14);
  const uint32_t words = u32(rco + 0x20);
  const uint32_t words_size = u32(rco + 0x24);
  const uint64_t data = u32(rco + 0x48);
  const uint64_t data_size = file_size > data ? file_size - data : 0;
  const auto word = [&](uint32_t at) -> std::string_view {
    if (at >= words_size)
      return {};
    const auto *text = reinterpret_cast<const char *>(rco + words + at);
    const void *nul = std::memchr(text, 0, words_size - at);
    if (!nul)
      return {};
    return std::string_view(text,
                            static_cast<size_t>(static_cast<const char *>(nul) - text));
  };
  const size_t names_end = static_cast<size_t>(names) + names_size;
  size_t pos = names;
  while (pos + 5 <= names_end) {
    const uint32_t node = u32(rco + pos);
    const unsigned char *text = rco + pos + 4;
    const auto *nul =
        static_cast<const unsigned char *>(std::memchr(text, 0, names_end - (pos + 4)));
    if (!nul)
      break;
    const std::string_view name(reinterpret_cast<const char *>(text),
                                static_cast<size_t>(nul - text));
    pos = (static_cast<size_t>(nul - rco) + 4) & ~size_t(3);
    if (name.empty() || out->count(name) || static_cast<uint64_t>(node) + 28 > tree_size)
      continue;
    const unsigned char *entry = rco + tree + node;
    const uint32_t attr_count = u32(entry + 4);
    if (word(u32(entry)) != "texture" || attr_count > 64 ||
        static_cast<uint64_t>(node) + 28 + 16ull * attr_count > tree_size)
      continue;
    const unsigned char *pick = nullptr;
    for (uint32_t k = 0; k < attr_count; ++k) {
      const unsigned char *attr = entry + 28 + 16 * k;
      if (u32(attr + 4) != 8)
        continue;
      const std::string_view attr_name = word(u32(attr));
      if (!pick || attr_name == "src") {
        pick = attr;
        if (attr_name == "src")
          break;
      }
    }
    if (!pick)
      continue;
    const uint32_t offset = u32(pick + 8);
    const uint32_t length = u32(pick + 12);
    if (length && length <= kMaxIcon &&
        static_cast<uint64_t>(offset) + length <= data_size)
      out->emplace(std::string(name), Span{file, data + offset, length});
  }
}

struct Alias {
  const char *name;
  const char *resource;
};
constexpr Alias kAliases[] = {
    {"trophy_platinum", "trophy_grade1_platinum"},
    {"trophy_gold", "trophy_grade2_gold"},
    {"trophy_silver", "trophy_grade3_silver"},
    {"trophy_bronze", "trophy_grade4_bronze"},
    {"trophy_hidden", "trophy_grade_hidden"},
};
constexpr const char *kPrefixes[] = {"iconid_", "emoji_", "system_assets_", ""};

inline const Span *resolve(const Index &index, std::string_view name) {
  for (const Alias &alias : kAliases)
    if (name == alias.name) {
      name = alias.resource;
      break;
    }
  for (const char *prefix : kPrefixes) {
    std::string key(prefix);
    key.append(name);
    const auto it = index.find(key);
    if (it != index.end())
      return &it->second;
  }
  return nullptr;
}

inline const char *image_type(const unsigned char *p, size_t n) {
  if (n >= 8 && std::memcmp(p, "\x89PNG\r\n\x1a\n", 8) == 0)
    return "image/png";
  if ((n >= 5 && std::memcmp(p, "<?xml", 5) == 0) ||
      (n >= 4 && std::memcmp(p, "<svg", 4) == 0))
    return "image/svg+xml";
  return nullptr;
}

inline bool is_font(const unsigned char *p, size_t n) {
  return n >= 12 && (std::memcmp(p, "\0\1\0\0", 4) == 0 ||
                     std::memcmp(p, "OTTO", 4) == 0 ||
                     std::memcmp(p, "true", 4) == 0);
}

constexpr const char *kFontFolders[] = {"/preinst/common/font", "/system_ex/common_ex/font2"};
constexpr size_t kMaxSystemFont = 32u << 20;
constexpr size_t kMaxCmap = 1u << 20;
constexpr size_t kMaxHas = 16;

inline bool valid_font_name(std::string_view name) {
  if (name.size() < 5 || name.size() > kMaxName || name[0] == '.')
    return false;
  for (const char c : name) {
    const bool letter = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
    const bool digit = c >= '0' && c <= '9';
    if (!(letter || digit || c == '.' || c == '_' || c == '-'))
      return false;
  }
  char ext[4];
  for (size_t i = 0; i < 4; ++i) {
    const char c = name[name.size() - 4 + i];
    ext[i] = c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
  }
  return std::memcmp(ext, ".otf", 4) == 0 || std::memcmp(ext, ".ttf", 4) == 0;
}

inline const char *font_type(const unsigned char *p, size_t n) {
  if (!is_font(p, n))
    return nullptr;
  return std::memcmp(p, "OTTO", 4) == 0 ? "font/otf" : "font/ttf";
}

inline uint32_t be16(const unsigned char *p) {
  return static_cast<uint32_t>(p[0]) << 8 | static_cast<uint32_t>(p[1]);
}

inline uint32_t be32(const unsigned char *p) {
  return static_cast<uint32_t>(p[0]) << 24 | static_cast<uint32_t>(p[1]) << 16 |
         static_cast<uint32_t>(p[2]) << 8 | static_cast<uint32_t>(p[3]);
}

inline size_t table_dir_size(const unsigned char *head, size_t n) {
  if (n < 12)
    return 0;
  return 12 + 16 * static_cast<size_t>(be16(head + 4));
}

inline bool find_table(const unsigned char *dir, size_t n, const char *tag, uint32_t *offset,
                       uint32_t *length) {
  if (n < 12)
    return false;
  const size_t table_count = be16(dir + 4);
  for (size_t i = 0; i < table_count && 12 + 16 * (i + 1) <= n; ++i) {
    const unsigned char *entry = dir + 12 + 16 * i;
    if (std::memcmp(entry, tag, 4) == 0) {
      *offset = be32(entry + 8);
      *length = be32(entry + 12);
      return true;
    }
  }
  return false;
}

inline bool cmap_has(const unsigned char *cmap, size_t n, uint32_t code) {
  if (n < 4)
    return false;
  const size_t record_count = be16(cmap + 2);
  for (size_t i = 0; i < record_count && 4 + 8 * (i + 1) <= n; ++i) {
    const unsigned char *record = cmap + 4 + 8 * i;
    const uint32_t platform = be16(record);
    const uint32_t encoding = be16(record + 2);
    const uint32_t subtable_offset = be32(record + 4);
    const bool unicode =
        platform == 0 || (platform == 3 && (encoding == 1 || encoding == 10));
    if (!unicode || subtable_offset > n || n - subtable_offset < 4)
      continue;
    const unsigned char *subtable = cmap + subtable_offset;
    const size_t room = n - subtable_offset;
    const uint32_t format = be16(subtable);
    if (format == 12 && room >= 16) {
      const uint64_t group_count = be32(subtable + 12);
      if (group_count > (room - 16) / 12)
        continue;
      for (uint64_t g = 0; g < group_count; ++g) {
        const unsigned char *group = subtable + 16 + 12 * g;
        const uint32_t first = be32(group);
        const uint32_t last = be32(group + 4);
        if (first <= code && code <= last)
          return be32(group + 8) + (code - first) != 0;
      }
    } else if (format == 4 && code <= 0xffff && room >= 14) {
      const size_t segment_count = be16(subtable + 6) / 2;
      if (16 + 8 * segment_count > room)
        continue;
      const unsigned char *ends = subtable + 14;
      const unsigned char *starts = ends + 2 * segment_count + 2;
      const unsigned char *deltas = starts + 2 * segment_count;
      const unsigned char *range_offsets = deltas + 2 * segment_count;
      for (size_t s = 0; s < segment_count; ++s) {
        if (be16(ends + 2 * s) < code)
          continue;
        const uint32_t start = be16(starts + 2 * s);
        if (start > code)
          break;
        const uint32_t delta = be16(deltas + 2 * s);
        const uint32_t range_offset = be16(range_offsets + 2 * s);
        if (range_offset == 0)
          return ((code + delta) & 0xffff) != 0;
        const size_t glyph_offset =
            static_cast<size_t>(range_offsets + 2 * s - subtable) + range_offset +
            2 * (code - start);
        if (glyph_offset + 2 > room)
          return false;
        const uint32_t glyph = be16(subtable + glyph_offset);
        return glyph != 0 && ((glyph + delta) & 0xffff) != 0;
      }
    }
  }
  return false;
}

inline bool parse_has(std::string_view text, std::vector<uint32_t> *out) {
  out->clear();
  if (!text.empty() && text.back() == ',')
    return false;
  const auto hex_digit = [](char c) -> int {
    if (c >= '0' && c <= '9')
      return c - '0';
    if (c >= 'a' && c <= 'f')
      return c - 'a' + 10;
    if (c >= 'A' && c <= 'F')
      return c - 'A' + 10;
    return -1;
  };
  while (!text.empty()) {
    const size_t comma = text.find(',');
    const std::string_view part = text.substr(0, comma);
    text.remove_prefix(comma == std::string_view::npos ? text.size() : comma + 1);
    if (part.empty() || part.size() > 6 || out->size() >= kMaxHas)
      return false;
    uint32_t value = 0;
    for (const char c : part) {
      const int digit = hex_digit(c);
      if (digit < 0)
        return false;
      value = value * 16 + static_cast<uint32_t>(digit);
    }
    if (value > 0x10ffff)
      return false;
    out->push_back(value);
  }
  return !out->empty();
}

}
