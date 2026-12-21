/*
Copyright (C) 2026 ItsJokerZz

This program is free software; you can redistribute it and/or modify it
under the terms of the GNU General Public License as published by the
Free Software Foundation; either version 3, or (at your option) any
later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program; see the file COPYING. If not, see
<http://www.gnu.org/licenses/>.
*/

#include "aniketos_shell/folders/folders.hpp"
#include "aniketos_shell/system_ui/game_icons.hpp"
#include "folders_compat.hpp"

#include <aniketos/distribution.h>
#include <algorithm>
#include <array>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <dirent.h>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

namespace {
constexpr int kCardSize = 512;
constexpr int kCardPadding = 12;
constexpr int kCellGap = 8;
constexpr int kCellSize = (kCardSize - 2 * kCardPadding - kCellGap) / 2;
constexpr uint32_t kCardVersion = 9;
constexpr char kIconDir[] = ANIKETOS_DIST_USER_DATA_ROOT "/folders/";
constexpr char kGlyphPath[] =
    ANIKETOS_DIST_USER_DATA_ROOT "/assets/icon_folder.png";
constexpr char kGlyphFallbackPath[] =
    ANIKETOS_DIST_DATA_ROOT "/assets/icon_folder.png";
constexpr int kGlyphCanvas = 64;
constexpr int kGlyphBox = 52;
constexpr int kGlyphWidth = 96;
constexpr int kGlyphCell = 166;
constexpr size_t kMaxIconFileSize = 8u * 1024 * 1024;
constexpr size_t kMaxInflatedIconSize = kMaxIconFileSize * 2;

struct BitReader {
  const uint8_t *data;
  size_t size;
  size_t position = 0;
  uint32_t buffer = 0;
  int buffered_bits = 0;
  bool failed = false;

  int read(int bit_count) {
    while (buffered_bits < bit_count) {
      if (position >= size) {
        failed = true;
        return 0;
      }

      buffer |= static_cast<uint32_t>(data[position++]) << buffered_bits;
      buffered_bits += 8;
    }

    const int value =
        static_cast<int>(buffer & ((1u << bit_count) - 1u));
    buffer >>= bit_count;
    buffered_bits -= bit_count;
    return value;
  }
};

struct HuffmanTable {
  uint16_t counts[16] = {};
  uint16_t symbols[288] = {};
};

void build_huffman(HuffmanTable &table, const uint8_t *lengths, int count) {
  uint16_t offsets[16] = {};

  std::memset(table.counts, 0, sizeof(table.counts));
  for (int i = 0; i < count; ++i)
    ++table.counts[lengths[i]];

  table.counts[0] = 0;
  offsets[1] = 0;
  for (int length = 1; length < 15; ++length)
    offsets[length + 1] = offsets[length] + table.counts[length];

  for (int symbol = 0; symbol < count; ++symbol)
    if (lengths[symbol] != 0)
      table.symbols[offsets[lengths[symbol]]++] =
          static_cast<uint16_t>(symbol);
}

int decode_symbol(BitReader &bits, const HuffmanTable &table) {
  int code = 0;
  int first = 0;
  int index = 0;

  for (int length = 1; length < 16; ++length) {
    code |= bits.read(1);
    if (bits.failed)
      return -1;

    const int count = table.counts[length];
    if (code - count < first)
      return table.symbols[index + (code - first)];

    index += count;
    first += count;
    first <<= 1;
    code <<= 1;
  }

  return -1;
}

constexpr uint16_t kLengthBase[] = {3,  4,  5,  6,  7,  8,  9,  10,  11, 13,
                                    15, 17, 19, 23, 27, 31, 35, 43,  51, 59,
                                    67, 83, 99, 115, 131, 163, 195, 227, 258};
constexpr uint16_t kLengthExtra[] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1,
                                     1, 1, 2, 2, 2, 2, 3, 3, 3, 3,
                                     4, 4, 4, 4, 5, 5, 5, 5, 0};
constexpr uint16_t kDistanceBase[] = {
    1,    2,    3,    4,    5,    7,    9,    13,    17,    25,
    33,   49,   65,   97,   129,  193,  257,  385,   513,   769,
    1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
constexpr uint16_t kDistanceExtra[] = {0, 0, 0,  0,  1,  1,  2,  2,  3,  3,
                                       4, 4, 5,  5,  6,  6,  7,  7,  8,  8,
                                       9, 9, 10, 10, 11, 11, 12, 12, 13, 13};

bool inflate_huffman_block(BitReader &bits, std::vector<uint8_t> &output,
                           const HuffmanTable &literal_table,
                           const HuffmanTable &distance_table) {
  for (;;) {
    int symbol = decode_symbol(bits, literal_table);
    if (symbol < 0)
      return false;

    if (symbol < 256) {
      if (output.size() >= kMaxInflatedIconSize)
        return false;

      output.push_back(static_cast<uint8_t>(symbol));
    } else if (symbol == 256) {
      return true;
    } else {
      symbol -= 257;
      if (symbol >= 29)
        return false;

      const int length =
          kLengthBase[symbol] + bits.read(kLengthExtra[symbol]);
      const int distance_symbol = decode_symbol(bits, distance_table);
      if (distance_symbol < 0 || distance_symbol >= 30)
        return false;

      const size_t distance =
          kDistanceBase[distance_symbol] +
          bits.read(kDistanceExtra[distance_symbol]);
      if (bits.failed || distance > output.size() ||
          static_cast<size_t>(length) > kMaxInflatedIconSize - output.size())
        return false;

      for (int i = 0; i < length; ++i)
        output.push_back(output[output.size() - distance]);
    }

    if (bits.failed)
      return false;
  }
}

bool inflate(const uint8_t *data, size_t size, std::vector<uint8_t> &output) {
  BitReader bits{data, size};
  int final_block = 0;

  do {
    final_block = bits.read(1);
    const int block_type = bits.read(2);
    if (bits.failed)
      return false;

    if (block_type == 0) {
      bits.buffer = 0;
      bits.buffered_bits = 0;
      if (bits.position + 4 > size)
        return false;

      const unsigned length =
          data[bits.position] |
          (static_cast<unsigned>(data[bits.position + 1]) << 8);
      const unsigned inverse_length =
          data[bits.position + 2] |
          (static_cast<unsigned>(data[bits.position + 3]) << 8);
      bits.position += 4;
      if ((length ^ 0xffffu) != inverse_length ||
          length > size - bits.position ||
          output.size() > kMaxInflatedIconSize ||
          length > kMaxInflatedIconSize - output.size())
        return false;

      output.insert(output.end(), data + bits.position,
                    data + bits.position + length);
      bits.position += length;
    } else if (block_type == 1) {
      uint8_t lengths[288];
      HuffmanTable literal_table;
      HuffmanTable distance_table;

      for (int i = 0; i < 144; ++i)
        lengths[i] = 8;
      for (int i = 144; i < 256; ++i)
        lengths[i] = 9;
      for (int i = 256; i < 280; ++i)
        lengths[i] = 7;
      for (int i = 280; i < 288; ++i)
        lengths[i] = 8;
      build_huffman(literal_table, lengths, 288);

      for (int i = 0; i < 30; ++i)
        lengths[i] = 5;
      build_huffman(distance_table, lengths, 30);

      if (!inflate_huffman_block(bits, output, literal_table, distance_table))
        return false;
    } else if (block_type == 2) {
      constexpr uint8_t kCodeLengthOrder[19] = {
          16, 17, 18, 0, 8,  7, 9,  6, 10, 5,
          11, 4,  12, 3, 13, 2, 14, 1, 15};
      uint8_t lengths[320] = {};
      HuffmanTable code_table;
      HuffmanTable literal_table;
      HuffmanTable distance_table;
      const int literal_count = bits.read(5) + 257;
      const int distance_count = bits.read(5) + 1;
      const int code_count = bits.read(4) + 4;

      if (literal_count > 286 || distance_count > 30)
        return false;

      for (int i = 0; i < code_count; ++i)
        lengths[kCodeLengthOrder[i]] = static_cast<uint8_t>(bits.read(3));
      build_huffman(code_table, lengths, 19);

      std::memset(lengths, 0, sizeof(lengths));

      int index = 0;
      while (index < literal_count + distance_count) {
        const int symbol = decode_symbol(bits, code_table);
        if (symbol < 0)
          return false;

        if (symbol < 16) {
          lengths[index++] = static_cast<uint8_t>(symbol);
        } else {
          int repeat = 0;
          uint8_t value = 0;

          if (symbol == 16) {
            if (index == 0)
              return false;

            value = lengths[index - 1];
            repeat = 3 + bits.read(2);
          } else if (symbol == 17) {
            repeat = 3 + bits.read(3);
          } else {
            repeat = 11 + bits.read(7);
          }

          if (index + repeat > literal_count + distance_count)
            return false;

          while (repeat-- > 0)
            lengths[index++] = value;
        }
      }

      build_huffman(literal_table, lengths, literal_count);
      build_huffman(distance_table, lengths + literal_count, distance_count);

      if (!inflate_huffman_block(bits, output, literal_table, distance_table))
        return false;
    } else {
      return false;
    }
  } while (final_block == 0);

  return true;
}

uint32_t read_be32(const uint8_t *data) {
  return (static_cast<uint32_t>(data[0]) << 24) |
         (static_cast<uint32_t>(data[1]) << 16) |
         (static_cast<uint32_t>(data[2]) << 8) |
         static_cast<uint32_t>(data[3]);
}

struct Image {
  int width = 0;
  int height = 0;
  std::vector<uint8_t> rgba;
};

bool valid_png_depth(int color_type, int bit_depth) {
  switch (color_type) {
  case 0:
    return bit_depth == 1 || bit_depth == 2 || bit_depth == 4 ||
           bit_depth == 8 || bit_depth == 16;
  case 2:
  case 4:
  case 6:
    return bit_depth == 8 || bit_depth == 16;
  case 3:
    return bit_depth == 1 || bit_depth == 2 || bit_depth == 4 ||
           bit_depth == 8;
  default:
    return false;
  }
}

bool decode_png(const std::string &path, Image &image) {
  struct stat file_info;
  if (stat(path.c_str(), &file_info) != 0 || file_info.st_size < 33 ||
      static_cast<size_t>(file_info.st_size) > kMaxIconFileSize)
    return false;

  const std::string data = read_text_file_full(path);
  if (data.size() < 33 || data.size() > kMaxIconFileSize ||
      std::memcmp(data.data(), "\x89PNG\r\n\x1a\n", 8) != 0)
    return false;

  const auto *bytes = reinterpret_cast<const uint8_t *>(data.data());
  size_t position = 8;
  int bit_depth = 0;
  int color_type = 0;
  int interlace = 0;
  std::vector<uint8_t> idat;
  std::vector<uint8_t> palette;
  std::vector<uint8_t> transparency;

  while (position + 12 <= data.size()) {
    const uint32_t chunk_length = read_be32(bytes + position);
    const uint8_t *chunk_type = bytes + position + 4;
    const uint8_t *chunk_data = bytes + position + 8;

    if (chunk_length > data.size() - position - 12)
      return false;

    if (std::memcmp(chunk_type, "IHDR", 4) == 0 && chunk_length >= 13) {
      const uint32_t width = read_be32(chunk_data);
      const uint32_t height = read_be32(chunk_data + 4);
      if (width == 0 || width > 4096 || height == 0 || height > 4096)
        return false;
      image.width = static_cast<int>(width);
      image.height = static_cast<int>(height);
      bit_depth = chunk_data[8];
      color_type = chunk_data[9];
      interlace = chunk_data[12];
    } else if (std::memcmp(chunk_type, "PLTE", 4) == 0) {
      palette.assign(chunk_data, chunk_data + chunk_length);
    } else if (std::memcmp(chunk_type, "tRNS", 4) == 0) {
      transparency.assign(chunk_data, chunk_data + chunk_length);
    } else if (std::memcmp(chunk_type, "IDAT", 4) == 0) {
      idat.insert(idat.end(), chunk_data, chunk_data + chunk_length);
    } else if (std::memcmp(chunk_type, "IEND", 4) == 0) {
      break;
    }

    position += 12 + chunk_length;
  }

  const int channels = color_type == 6   ? 4
                       : color_type == 2 ? 3
                       : color_type == 4 ? 2
                       : color_type == 3 ? 1
                       : color_type == 0 ? 1
                                         : 0;
  if (!valid_png_depth(color_type, bit_depth) || interlace != 0 ||
      channels == 0 || image.width <= 0 || image.height <= 0 ||
      image.width > 4096 || image.height > 4096 || idat.size() < 6 ||
      (color_type == 3 && palette.size() < 3))
    return false;

  std::vector<uint8_t> raw;
  if (!inflate(idat.data() + 2, idat.size() - 6, raw))
    return false;

  const size_t bits_per_pixel =
      static_cast<size_t>(channels) * static_cast<size_t>(bit_depth);
  const size_t stride =
      (static_cast<size_t>(image.width) * bits_per_pixel + 7) / 8;
  const size_t filter_bpp = std::max<size_t>(1, (bits_per_pixel + 7) / 8);
  const size_t row_size = stride + 1;
  if (raw.size() < row_size * image.height)
    return false;

  std::vector<uint8_t> pixels(stride * image.height);
  for (int y = 0; y < image.height; ++y) {
    const uint8_t *filtered_row =
        raw.data() + static_cast<size_t>(y) * row_size;
    uint8_t *row = pixels.data() + static_cast<size_t>(y) * stride;
    const uint8_t *previous_row = y > 0 ? row - stride : nullptr;

    for (size_t x = 0; x < stride; ++x) {
      const int left = x >= filter_bpp ? row[x - filter_bpp] : 0;
      const int above = previous_row ? previous_row[x] : 0;
      const int upper_left =
          previous_row && x >= filter_bpp ? previous_row[x - filter_bpp] : 0;
      int value = filtered_row[x + 1];

      switch (filtered_row[0]) {
      case 0:
        break;
      case 1:
        value += left;
        break;
      case 2:
        value += above;
        break;
      case 3:
        value += (left + above) / 2;
        break;
      case 4: {
        const int estimate = left + above - upper_left;
        const int left_distance = std::abs(estimate - left);
        const int above_distance = std::abs(estimate - above);
        const int upper_left_distance = std::abs(estimate - upper_left);
        value += left_distance <= above_distance &&
                         left_distance <= upper_left_distance
                     ? left
                     : above_distance <= upper_left_distance ? above
                                                             : upper_left;
        break;
      }
      default:
        return false;
      }

      row[x] = static_cast<uint8_t>(value);
    }
  }

  const auto sample = [&](int y, int x, int channel) -> uint32_t {
    const uint8_t *row =
        pixels.data() + static_cast<size_t>(y) * stride;
    if (bit_depth >= 8) {
      const size_t bytes_per_sample = static_cast<size_t>(bit_depth / 8);
      const size_t offset =
          (static_cast<size_t>(x) * channels + channel) * bytes_per_sample;
      if (bit_depth == 8)
        return row[offset];
      return (static_cast<uint32_t>(row[offset]) << 8) | row[offset + 1];
    }
    const size_t bit = static_cast<size_t>(x) * bit_depth;
    const int shift = 8 - bit_depth - static_cast<int>(bit % 8);
    const uint32_t mask = (1u << bit_depth) - 1u;
    return (row[bit / 8] >> shift) & mask;
  };
  const auto scale = [&](uint32_t value) -> uint8_t {
    if (bit_depth == 16)
      return static_cast<uint8_t>(value >> 8);
    if (bit_depth == 8)
      return static_cast<uint8_t>(value);
    return static_cast<uint8_t>(value * 255u / ((1u << bit_depth) - 1u));
  };
  const auto transparent_gray = [&]() -> uint32_t {
    return transparency.size() >= 2
               ? (static_cast<uint32_t>(transparency[0]) << 8) |
                     transparency[1]
               : 0xffffffffu;
  };
  const auto transparent_rgb = [&](int channel) -> uint32_t {
    const size_t offset = static_cast<size_t>(channel) * 2;
    if (transparency.size() < 6)
      return 0xffffffffu;
    return (static_cast<uint32_t>(transparency[offset]) << 8) |
           transparency[offset + 1];
  };

  image.rgba.resize(static_cast<size_t>(image.width) * image.height * 4);
  for (int y = 0; y < image.height; ++y) {
    for (int x = 0; x < image.width; ++x) {
      uint8_t *destination =
          image.rgba.data() +
          (static_cast<size_t>(y) * image.width + x) * 4;
      if (color_type == 3) {
        uint32_t index = sample(y, x, 0);
        size_t palette_offset = static_cast<size_t>(index) * 3;
        if (palette_offset + 2 >= palette.size()) {
          index = 0;
          palette_offset = 0;
        }
        destination[0] = palette[palette_offset];
        destination[1] = palette[palette_offset + 1];
        destination[2] = palette[palette_offset + 2];
        destination[3] = index < transparency.size() ? transparency[index] : 255;
      } else if (color_type == 0 || color_type == 4) {
        const uint32_t gray = sample(y, x, 0);
        const uint8_t shown = scale(gray);
        destination[0] = shown;
        destination[1] = shown;
        destination[2] = shown;
        const uint8_t alpha =
            color_type == 4 ? scale(sample(y, x, 1))
                            : (gray == transparent_gray() ? 0 : 255);
        destination[3] = alpha;
      } else {
        const uint32_t red = sample(y, x, 0);
        const uint32_t green = sample(y, x, 1);
        const uint32_t blue = sample(y, x, 2);
        destination[0] = scale(red);
        destination[1] = scale(green);
        destination[2] = scale(blue);
        const bool transparent =
            color_type == 2 && transparency.size() >= 6 &&
            red == transparent_rgb(0) && green == transparent_rgb(1) &&
            blue == transparent_rgb(2);
        destination[3] =
            color_type == 6 ? scale(sample(y, x, 3))
                            : (transparent ? 0 : 255);
      }
    }
  }

  return true;
}

uint32_t crc32(uint32_t crc, const uint8_t *data, size_t size) {
  static const auto table = [] {
    std::array<uint32_t, 256> values{};
    for (uint32_t n = 0; n < 256; ++n) {
      uint32_t c = n;
      for (int bit = 0; bit < 8; ++bit)
        c = (c & 1u) != 0 ? 0xedb88320u ^ (c >> 1) : c >> 1;
      values[n] = c;
    }
    return values;
  }();

  crc = ~crc;
  for (size_t i = 0; i < size; ++i)
    crc = table[(crc ^ data[i]) & 0xffu] ^ (crc >> 8);

  return ~crc;
}

void append_be32(std::string &output, uint32_t value) {
  output.push_back(static_cast<char>(value >> 24));
  output.push_back(static_cast<char>(value >> 16));
  output.push_back(static_cast<char>(value >> 8));
  output.push_back(static_cast<char>(value));
}

void append_png_chunk(std::string &output, const char *type,
                      const std::string &body) {
  append_be32(output, static_cast<uint32_t>(body.size()));
  const size_t start = output.size();
  output.append(type, 4);
  output += body;
  append_be32(output,
              crc32(0,
                    reinterpret_cast<const uint8_t *>(output.data()) + start,
                    output.size() - start));
}

struct BitWriter {
  std::string bytes;
  uint32_t buffer = 0;
  int buffered_bits = 0;

  void write_bits(uint32_t value, int bit_count) {
    buffer |= value << buffered_bits;
    buffered_bits += bit_count;
    while (buffered_bits >= 8) {
      bytes.push_back(static_cast<char>(buffer & 0xffu));
      buffer >>= 8;
      buffered_bits -= 8;
    }
  }

  void write_huffman_code(uint32_t value, int bit_count) {
    uint32_t reversed = 0;
    for (int i = 0; i < bit_count; ++i)
      reversed = (reversed << 1) | ((value >> i) & 1u);
    write_bits(reversed, bit_count);
  }

  void write_fixed_symbol(int symbol) {
    if (symbol < 144)
      write_huffman_code(0x30 + symbol, 8);
    else if (symbol < 256)
      write_huffman_code(0x190 + symbol - 144, 9);
    else if (symbol < 280)
      write_huffman_code(symbol - 256, 7);
    else
      write_huffman_code(0xc0 + symbol - 280, 8);
  }

  void flush() {
    if (buffered_bits > 0)
      bytes.push_back(static_cast<char>(buffer & 0xffu));
    buffer = 0;
    buffered_bits = 0;
  }
};

std::string deflate_fixed(const std::string &data) {
  constexpr int kHashBits = 15;
  constexpr int kWindowSize = 32768;
  constexpr int kMaxChainLength = 24;
  const auto *bytes = reinterpret_cast<const uint8_t *>(data.data());
  const int size = static_cast<int>(data.size());
  std::vector<int> head(1 << kHashBits, -1);
  std::vector<int> previous(size, -1);
  BitWriter writer;

  writer.write_bits(1, 1);
  writer.write_bits(1, 2);

  const auto hash_at = [&](int index) {
    const uint32_t value =
        (static_cast<uint32_t>(bytes[index]) << 16) |
        (static_cast<uint32_t>(bytes[index + 1]) << 8) |
        static_cast<uint32_t>(bytes[index + 2]);
    return static_cast<int>((value * 2654435761u) >> (32 - kHashBits));
  };

  const auto insert_position = [&](int index) {
    if (index + 2 < size) {
      const int hash = hash_at(index);
      previous[index] = head[hash];
      head[hash] = index;
    }
  };

  int position = 0;
  while (position < size) {
    int best_length = 0;
    int match_position = 0;

    if (position + 2 < size) {
      int candidate = head[hash_at(position)];
      for (int step = 0; candidate >= 0 && step < kMaxChainLength; ++step) {
        if (position - candidate > kWindowSize)
          break;

        int length = 0;
        while (length < 258 && position + length < size &&
               bytes[candidate + length] == bytes[position + length])
          ++length;

        if (length > best_length) {
          best_length = length;
          match_position = candidate;
        }
        candidate = previous[candidate];
      }
    }

    if (best_length >= 3) {
      int length_code = 28;
      if (best_length != 258)
        for (length_code = 27;
             length_code > 0 && kLengthBase[length_code] > best_length;
             --length_code)
          ;

      writer.write_fixed_symbol(257 + length_code);
      writer.write_bits(best_length - kLengthBase[length_code],
                        kLengthExtra[length_code]);

      const int distance = position - match_position;
      int distance_code = 29;
      while (distance_code > 0 && kDistanceBase[distance_code] > distance)
        --distance_code;
      writer.write_huffman_code(distance_code, 5);
      writer.write_bits(distance - kDistanceBase[distance_code],
                        kDistanceExtra[distance_code]);

      for (int offset = 0; offset < best_length; ++offset)
        insert_position(position + offset);
      position += best_length;
    } else {
      writer.write_fixed_symbol(bytes[position]);
      insert_position(position);
      ++position;
    }
  }

  writer.write_fixed_symbol(256);
  writer.flush();
  return writer.bytes;
}

std::string encode_png(const std::vector<uint8_t> &rgba, int size) {
  std::string scanlines;
  scanlines.reserve(static_cast<size_t>(size) * (1 + size * 3));

  for (int y = 0; y < size; ++y) {
    scanlines.push_back(1);
    for (int x = 0; x < size; ++x) {
      for (int channel = 0; channel < 3; ++channel) {
        const size_t offset =
            (static_cast<size_t>(y) * size + x) * 4 + channel;
        const int current = rgba[offset];
        const int left = x > 0 ? rgba[offset - 4] : 0;
        scanlines.push_back(
            static_cast<char>(static_cast<uint8_t>(current - left)));
      }
    }
  }

  std::string compressed("\x78\x5e", 2);
  uint32_t adler_a = 1;
  uint32_t adler_b = 0;
  for (unsigned char byte : scanlines) {
    adler_a = (adler_a + byte) % 65521;
    adler_b = (adler_b + adler_a) % 65521;
  }
  compressed += deflate_fixed(scanlines);
  append_be32(compressed, (adler_b << 16) | adler_a);

  std::string ihdr;
  append_be32(ihdr, static_cast<uint32_t>(size));
  append_be32(ihdr, static_cast<uint32_t>(size));
  ihdr.push_back(8);
  ihdr.push_back(2);
  ihdr.push_back(0);
  ihdr.push_back(0);
  ihdr.push_back(0);

  std::string png("\x89PNG\r\n\x1a\n", 8);
  append_png_chunk(png, "IHDR", ihdr);
  append_png_chunk(png, "IDAT", compressed);
  append_png_chunk(png, "IEND", "");
  return png;
}

void paint_bilinear(std::vector<uint8_t> &card, const Image &image, int left,
                    int top, int cell) {
  const float gain = static_cast<float>(cell) / image.width;

  for (int y = 0; y < cell; ++y) {
    const float source_y = std::clamp(
        (y + 0.5f) * image.height / cell - 0.5f, 0.0f,
        static_cast<float>(image.height - 1));
    const int y0 = static_cast<int>(source_y);
    const int y1 = std::min(y0 + 1, image.height - 1);
    const float weight_y = source_y - y0;

    for (int x = 0; x < cell; ++x) {
      const float source_x = std::clamp(
          (x + 0.5f) * image.width / cell - 0.5f, 0.0f,
          static_cast<float>(image.width - 1));
      const int x0 = static_cast<int>(source_x);
      const int x1 = std::min(x0 + 1, image.width - 1);
      const float weight_x = source_x - x0;
      const int corners[4][2] = {{x0, y0}, {x1, y0}, {x0, y1}, {x1, y1}};
      const float weights[4] = {
          (1.0f - weight_x) * (1.0f - weight_y),
          weight_x * (1.0f - weight_y),
          (1.0f - weight_x) * weight_y,
          weight_x * weight_y};
      float sums[4] = {};

      for (int corner = 0; corner < 4; ++corner) {
        const uint8_t *pixel =
            image.rgba.data() +
            (static_cast<size_t>(corners[corner][1]) * image.width +
             corners[corner][0]) *
                4;
        const float coverage = weights[corner] * pixel[3];
        for (int channel = 0; channel < 3; ++channel)
          sums[channel] += coverage * pixel[channel];
        sums[3] += coverage;
      }

      uint8_t *destination =
          card.data() +
          (static_cast<size_t>(top + y) * kCardSize + left + x) * 4;
      const float alpha =
          std::clamp((sums[3] - 127.5f) * gain + 127.5f, 0.0f, 255.0f);

      if (sums[3] > 0.0f)
        for (int channel = 0; channel < 3; ++channel)
          destination[channel] = static_cast<uint8_t>(
              (sums[channel] / sums[3] * alpha +
               destination[channel] * (255.0f - alpha)) /
                  255.0f +
              0.5f);

      destination[3] = 255;
    }
  }
}

void paint_image(std::vector<uint8_t> &card, const Image &image, int left,
                 int top, int cell) {
  if (cell > image.width && cell > image.height) {
    paint_bilinear(card, image, left, top, cell);
    return;
  }

  for (int y = 0; y < cell; ++y) {
    const int y0 = y * image.height / cell;
    const int y1 = std::max(y0 + 1, (y + 1) * image.height / cell);

    for (int x = 0; x < cell; ++x) {
      const int x0 = x * image.width / cell;
      const int x1 = std::max(x0 + 1, (x + 1) * image.width / cell);
      unsigned sums[4] = {};
      unsigned sample_count = 0;

      for (int sy = y0; sy < y1; ++sy)
        for (int sx = x0; sx < x1; ++sx) {
          const uint8_t *pixel =
              image.rgba.data() +
              (static_cast<size_t>(sy) * image.width + sx) * 4;
          for (int channel = 0; channel < 4; ++channel)
            sums[channel] += pixel[channel];
          ++sample_count;
        }

      uint8_t *destination =
          card.data() +
          (static_cast<size_t>(top + y) * kCardSize + left + x) * 4;
      const unsigned alpha = sums[3] / sample_count;
      for (int channel = 0; channel < 3; ++channel)
        destination[channel] = static_cast<uint8_t>(
            (sums[channel] / sample_count * alpha +
             destination[channel] * (255 - alpha)) /
            255);
      destination[3] = 255;
    }
  }
}

bool regular_icon_file(const std::string &path) {
  struct stat info {};
  return stat(path.c_str(), &info) == 0 && S_ISREG(info.st_mode) &&
         access(path.c_str(), R_OK) == 0;
}

std::vector<std::string> title_icon_paths(const std::string &title) {
  std::vector<std::string> paths;
  const std::string custom = GameIcons::TitleIconPath(title);
  if (custom.size() >= 4) {
    std::string extension = custom.substr(custom.size() - 4);
    for (char &c : extension)
      c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (extension == ".png")
      paths.push_back(custom);
  }
  for (const std::string &path :
       {"/user/appmeta/" + title + "/icon0.png",
        "/user/appmeta/external/" + title + "/icon0.png",
        "/system_data/priv/appmeta/" + title + "/icon0.png",
        "/system_data/priv/appmeta/external/" + title + "/icon0.png",
        "/user/app/" + title + "/sce_sys/icon0.png"})
    paths.push_back(path);
  std::string mount = read_text_file_full("/user/app/" + title + "/mount.lnk");
  while (!mount.empty() &&
         (mount.back() == '\0' || mount.back() == ' ' || mount.back() == '\t' ||
          mount.back() == '\r' || mount.back() == '\n'))
    mount.pop_back();
  while (!mount.empty() &&
         (mount.front() == ' ' || mount.front() == '\t' ||
          mount.front() == '\r' || mount.front() == '\n'))
    mount.erase(mount.begin());
  if (!mount.empty() && mount.front() == '/') {
    paths.push_back(mount + "/sce_sys/icon0.png");
    paths.push_back(mount + "/icon0.png");
  }
  return paths;
}

void paint_folder_glyph(std::vector<uint8_t> &card, int left, int top,
                        int cell) {
  const int x0 = left + cell / 8;
  const int x1 = left + cell - cell / 8;
  const int y0 = top + cell / 3;
  const int y1 = top + cell - cell / 6;
  const int tab_x1 = x0 + cell / 3;
  const int tab_y0 = y0 - cell / 9;
  const auto fill = [&](int rect_left, int rect_top, int rect_right,
                        int rect_bottom, const uint8_t color[4]) {
    for (int y = std::max(top, rect_top);
         y < std::min(top + cell, rect_bottom); ++y) {
      for (int x = std::max(left, rect_left);
           x < std::min(left + cell, rect_right); ++x) {
        uint8_t *destination =
            card.data() +
            (static_cast<size_t>(y) * kCardSize + x) * 4;
        const int alpha = color[3];
        for (int channel = 0; channel < 3; ++channel)
          destination[channel] = static_cast<uint8_t>(
              (color[channel] * alpha +
               destination[channel] * (255 - alpha)) /
              255);
      }
    }
  };
  const uint8_t body[] = {214, 218, 228, 255};
  const uint8_t tab[] = {176, 182, 196, 255};
  fill(x0, tab_y0, tab_x1, y0 + 2, tab);
  fill(x0, y0, x1, y1, body);
}
}

std::string title_icon_path(const std::string &title) {
  for (const std::string &path : title_icon_paths(title))
    if (regular_icon_file(path))
      return path;
  return {};
}

std::string folder_icon(const std::vector<std::string> &titles) {
  std::vector<std::string> icon_files;
  for (const std::string &title : titles) {
    if (icon_files.size() == 3)
      break;

    for (const std::string &path : title_icon_paths(title)) {
      if (regular_icon_file(path)) {
        icon_files.push_back(path);
        break;
      }
    }
  }

  uint32_t cache_hash = 2166136261u;
  const auto mix_text = [&cache_hash](const std::string &text) {
    for (unsigned char byte : text)
      cache_hash = (cache_hash ^ byte) * 16777619u;
    cache_hash = (cache_hash ^ 0xffu) * 16777619u;
  };
  for (const std::string &title : titles)
    mix_text(title);
  for (const std::string &path : icon_files) {
    mix_text(path);
    struct stat info {};
    if (stat(path.c_str(), &info) == 0) {
      mix_text(std::to_string(static_cast<long long>(info.st_size)));
      mix_text(std::to_string(static_cast<long long>(info.st_mtime)));
    }
  }
  mix_text(std::to_string(kCardVersion));

  char icon_path[128];
  std::snprintf(icon_path, sizeof(icon_path), "%sfolder_%08x.png", kIconDir,
                static_cast<unsigned int>(cache_hash));
  if (access(icon_path, R_OK) == 0)
    return icon_path;

  std::vector<uint8_t> card(static_cast<size_t>(kCardSize) * kCardSize * 4);
  for (size_t i = 0; i < card.size(); i += 4) {
    card[i] = 38;
    card[i + 1] = 40;
    card[i + 2] = 48;
    card[i + 3] = 255;
  }

  int placed_icons = 0;
  for (size_t i = 0; i < icon_files.size(); ++i) {
    Image image;
    if (!decode_png(icon_files[i], image))
      continue;

    paint_image(card, image,
                kCardPadding + (placed_icons % 2) * (kCellSize + kCellGap),
                kCardPadding + (placed_icons / 2) * (kCellSize + kCellGap),
                kCellSize);
    ++placed_icons;
  }

  const int glyph_left = kCardPadding + kCellSize + kCellGap;
  const int glyph_top = kCardPadding + kCellSize + kCellGap;
  Image glyph;
  if (decode_png(kGlyphPath, glyph) ||
      decode_png(kGlyphFallbackPath, glyph)) {
    const int size =
        kCellSize * kGlyphWidth * kGlyphCanvas / (kGlyphCell * kGlyphBox);
    paint_image(card, glyph, glyph_left + (kCellSize - size) / 2,
                glyph_top + (kCellSize - size) / 2, size);
  } else {
    paint_folder_glyph(card, glyph_left, glyph_top, kCellSize);
  }

  mkdir(kIconDir, 0777);
  chmod(kIconDir, 0777);

  const std::string png_data = encode_png(card, kCardSize);
  const std::string temp_path = std::string(icon_path) + ".tmp";
  FILE *file = std::fopen(temp_path.c_str(), "wb");
  if (!file) {
    return {};
  }

  bool write_ok =
      std::fwrite(png_data.data(), 1, png_data.size(), file) == png_data.size();
  write_ok = std::fclose(file) == 0 && write_ok;
  if (!write_ok || std::rename(temp_path.c_str(), icon_path) != 0) {
    std::remove(temp_path.c_str());
    return {};
  }
  chmod(icon_path, 0666);

  return icon_path;
}

void folder_icons_prune(const std::vector<std::string> &keep) {
  DIR *directory = opendir(kIconDir);
  if (!directory)
    return;

  std::vector<std::string> stale_paths;
  const time_t now = std::time(nullptr);
  while (dirent *entry = readdir(directory)) {
    const std::string name = entry->d_name;
    const std::string path = std::string(kIconDir) + name;
    if (std::strncmp(name.c_str(), "folder_", 7) != 0 ||
        std::find(keep.begin(), keep.end(), path) != keep.end())
      continue;
    if (name.size() >= 4 && name.compare(name.size() - 4, 4, ".tmp") == 0) {
      struct stat info {};
      if (stat(path.c_str(), &info) == 0 && now - info.st_mtime < 60)
        continue;
    }
    stale_paths.push_back(path);
  }
  closedir(directory);

  for (const std::string &path : stale_paths)
    std::remove(path.c_str());
}
