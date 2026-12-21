#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace RcoNames {

constexpr size_t kHeaderSize = 0x18;

inline uint32_t U32(const unsigned char *p) {
  return static_cast<uint32_t>(p[0]) | static_cast<uint32_t>(p[1]) << 8 |
         static_cast<uint32_t>(p[2]) << 16 |
         static_cast<uint32_t>(p[3]) << 24;
}

inline size_t TableEnd(const unsigned char *head, size_t size) {
  if (size < kHeaderSize || std::memcmp(head, "RCOF", 4) != 0)
    return 0;
  const size_t offset = U32(head + 0x10);
  const size_t length = U32(head + 0x14);
  const size_t end = offset + length;
  return end < offset ? 0 : end;
}

inline bool Has(const unsigned char *rco, size_t size, const char *name) {
  const size_t end = TableEnd(rco, size);
  if (!end || end > size)
    return false;
  const unsigned char *first = rco + U32(rco + 0x10);
  const unsigned char *last = rco + end;
  const auto *wanted = reinterpret_cast<const unsigned char *>(name);
  const size_t length = std::strlen(name) + 1;
  return std::search(first, last, wanted, wanted + length) != last;
}

}
