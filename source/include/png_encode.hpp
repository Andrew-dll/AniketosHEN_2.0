#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace Png {

constexpr uint8_t kMagic[8] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n'};

namespace detail {

inline void write_be32(std::vector<uint8_t> &out, uint32_t value) {
  for (int shift = 24; shift >= 0; shift -= 8)
    out.push_back(static_cast<uint8_t>(value >> shift));
}

inline uint32_t crc32(const uint8_t *data, size_t size) {
  uint32_t crc = 0xffffffffu;
  for (size_t i = 0; i < size; ++i) {
    crc ^= data[i];
    for (int bit = 0; bit < 8; ++bit)
      crc = (crc >> 1) ^ (0xedb88320u & (0u - (crc & 1u)));
  }
  return ~crc;
}

inline void write_chunk(std::vector<uint8_t> &out, const char *type,
                        const std::vector<uint8_t> &body) {
  write_be32(out, static_cast<uint32_t>(body.size()));
  const size_t type_offset = out.size();
  out.insert(out.end(), type, type + 4);
  out.insert(out.end(), body.begin(), body.end());
  write_be32(out, crc32(out.data() + type_offset, out.size() - type_offset));
}

}

inline std::vector<uint8_t> Encode(int width, int height,
                                   const std::vector<uint8_t> &rgba) {
  if (width <= 0 || height <= 0)
    return {};
  const size_t row = static_cast<size_t>(width) * 4;
  const size_t rows = static_cast<size_t>(height);
  if (rgba.size() != row * rows)
    return {};
  std::vector<uint8_t> out;
  out.insert(out.end(), kMagic, kMagic + 8);
  std::vector<uint8_t> header;
  detail::write_be32(header, static_cast<uint32_t>(width));
  detail::write_be32(header, static_cast<uint32_t>(height));
  header.insert(header.end(), {8, 6, 0, 0, 0});
  detail::write_chunk(out, "IHDR", header);

  std::vector<uint8_t> raw;
  raw.reserve((row + 1) * rows);
  for (int y = 0; y < height; ++y) {
    raw.push_back(0);
    const uint8_t *line = rgba.data() + row * static_cast<size_t>(y);
    raw.insert(raw.end(), line, line + row);
  }
  std::vector<uint8_t> zlib = {0x78, 0x01};
  uint32_t adler_a = 1;
  uint32_t adler_b = 0;
  for (const uint8_t byte : raw) {
    adler_a = (adler_a + byte) % 65521;
    adler_b = (adler_b + adler_a) % 65521;
  }
  for (size_t at = 0; at < raw.size();) {
    const size_t take = std::min<size_t>(raw.size() - at, 65535);
    const bool last = at + take == raw.size();
    const uint16_t length = static_cast<uint16_t>(take);
    const uint16_t complement = static_cast<uint16_t>(~length);
    zlib.push_back(last ? 1 : 0);
    zlib.push_back(static_cast<uint8_t>(length));
    zlib.push_back(static_cast<uint8_t>(length >> 8));
    zlib.push_back(static_cast<uint8_t>(complement));
    zlib.push_back(static_cast<uint8_t>(complement >> 8));
    zlib.insert(zlib.end(), raw.begin() + static_cast<ptrdiff_t>(at),
                raw.begin() + static_cast<ptrdiff_t>(at + take));
    at += take;
  }
  detail::write_be32(zlib, (adler_b << 16) | adler_a);
  detail::write_chunk(out, "IDAT", zlib);
  detail::write_chunk(out, "IEND", {});
  return out;
}

}
