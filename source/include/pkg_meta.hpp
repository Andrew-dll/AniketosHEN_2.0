#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <functional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <unistd.h>

namespace pkg_meta {

constexpr uint32_t kSfo = 0x1000;
constexpr uint32_t kIcon = 0x1200;
constexpr uint32_t kParamJson = 0x2000;
constexpr size_t kMaxEntries = 1024;
constexpr size_t kMaxMeta = 256 * 1024;
constexpr size_t kMaxIcon = 1024 * 1024;

constexpr uint32_t be32(const uint8_t *bytes) {
  return static_cast<uint32_t>(bytes[0]) << 24 |
         static_cast<uint32_t>(bytes[1]) << 16 |
         static_cast<uint32_t>(bytes[2]) << 8 |
         static_cast<uint32_t>(bytes[3]);
}

constexpr uint32_t le32(const uint8_t *bytes) {
  return static_cast<uint32_t>(bytes[3]) << 24 |
         static_cast<uint32_t>(bytes[2]) << 16 |
         static_cast<uint32_t>(bytes[1]) << 8 |
         static_cast<uint32_t>(bytes[0]);
}

constexpr uint8_t kCntMagic[] = {0x7F, 'C', 'N', 'T'};
constexpr uint8_t kFihMagic[] = {0x7F, 'F', 'I', 'H'};
static_assert(be32(kCntMagic) == 0x7F434E54, "be32");
static_assert(le32(kCntMagic) == 0x544E437F, "le32");

inline bool has_magic(const uint8_t *bytes, size_t size) {
  return size >= 4 && (std::memcmp(bytes, kCntMagic, 4) == 0 ||
                       std::memcmp(bytes, kFihMagic, 4) == 0);
}

using ReadAt = std::function<bool(uint64_t offset, void *out, size_t size)>;

inline ReadAt fd_reader(int fd) {
  return [fd](uint64_t offset, void *out, size_t size) {
    return pread(fd, out, size, static_cast<off_t>(offset)) ==
           static_cast<ssize_t>(size);
  };
}

struct Table {
  uint8_t head[0x70] = {};
  uint64_t base = 0;
  bool ps5 = false;
  std::vector<uint8_t> rows;
};

inline Table read_table(const ReadAt &read) {
  Table table;
  if (!read(0, table.head, sizeof(table.head)))
    return table;
  if (be32(table.head) == be32(kFihMagic)) {
    table.ps5 = true;
    table.base = le32(table.head + 0x58) |
                 static_cast<uint64_t>(le32(table.head + 0x5C)) << 32;
    if (!read(table.base, table.head, sizeof(table.head)))
      return table;
  }
  const uint32_t count = be32(table.head + 0x10);
  if (be32(table.head) != be32(kCntMagic) || count > kMaxEntries)
    return table;
  std::vector<uint8_t> rows(count * size_t{0x20});
  if (read(table.base + be32(table.head + 0x18), rows.data(), rows.size()))
    table.rows = std::move(rows);
  return table;
}

inline std::vector<uint8_t> entry(const ReadAt &read, const Table &table,
                                  uint32_t id, size_t limit) {
  for (size_t row = 0; row + 0x20 <= table.rows.size(); row += 0x20) {
    if (be32(&table.rows[row]) != id)
      continue;
    const uint32_t size = be32(&table.rows[row + 0x14]);
    if (size == 0 || size > limit)
      return {};
    std::vector<uint8_t> data(size);
    if (!read(table.base + be32(&table.rows[row + 0x10]), data.data(), size))
      return {};
    return data;
  }
  return {};
}

inline bool has_entry(const Table &table, uint32_t id) {
  for (size_t row = 0; row + 0x20 <= table.rows.size(); row += 0x20)
    if (be32(&table.rows[row]) == id && be32(&table.rows[row + 0x14]) != 0)
      return true;
  return false;
}

inline std::string content_id(const Table &table) {
  constexpr size_t kContentIdLength = 36;
  const char *text = reinterpret_cast<const char *>(table.head + 0x40);
  const std::string id(text, kContentIdLength);
  if (id[6] != '-' || id[16] != '_')
    return {};
  for (const unsigned char c : id)
    if (c < 0x21 || c > 0x7E)
      return {};
  return id;
}

inline bool is_png(const std::vector<uint8_t> &bytes) {
  static constexpr uint8_t kPng[] = {0x89, 'P',  'N',  'G',
                                     '\r', '\n', 0x1A, '\n'};
  return bytes.size() >= sizeof(kPng) &&
         std::memcmp(bytes.data(), kPng, sizeof(kPng)) == 0;
}

inline bool install_path_allowed(std::string_view path) {
  if (path.size() < 6 || path.size() > 1024)
    return false;
  const bool on_usb = path.size() > 6 && path.compare(0, 4, "/usb") == 0 &&
                      path[4] >= '0' && path[4] <= '7' && path[5] == '/';
  const bool on_ext = path.compare(0, 8, "/mnt/ext") == 0 && path.size() > 10 &&
                      (path[8] == '0' || path[8] == '1') && path[9] == '/';
  if (!on_usb && !on_ext && path.compare(0, 11, "/user/data/") != 0)
    return false;
  for (const char c : path)
    if (static_cast<unsigned char>(c) < 0x20 || c == 0x7F || c == '\\')
      return false;
  if (path.find("/.") != std::string_view::npos ||
      path.find("//") != std::string_view::npos)
    return false;
  const std::string_view suffix = path.substr(path.size() - 4);
  return suffix[0] == '.' && (suffix[1] == 'p' || suffix[1] == 'P') &&
         (suffix[2] == 'k' || suffix[2] == 'K') &&
         (suffix[3] == 'g' || suffix[3] == 'G');
}

}
