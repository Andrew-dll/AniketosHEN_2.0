/* Copyright (C) 2026 AniketosHEN
 *
 * GPL-3.0-or-later. ELF-to-fake-SELF wrapper lifted from nexHEN
 * daemon/source/self.cpp (Copyright (C) 2026 ItsJokerZz) and SHA-256 from
 * daemon/source/crypto.cpp.
 */
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace aniketos::daemon::backend {

inline constexpr uint32_t kOrbisMagic = 0x1D3D154F;
inline constexpr uint32_t kProsperoMagic = 0xEEF51454;
inline constexpr uint32_t kSceDynlibData = 0x61000000;
inline constexpr uint32_t kSceRelro = 0x61000010;
inline constexpr uint32_t kSceComment = 0x6FFFFF00;
inline constexpr uint32_t kSceVersion = 0x6FFFFF01;

struct SelfHeader {
  uint32_t magic;
  uint8_t version;
  uint8_t mode;
  uint8_t endian;
  uint8_t attributes;
  uint32_t key_type;
  uint16_t header_size;
  uint16_t metadata_size;
  uint64_t file_size;
  uint16_t segment_count;
  uint16_t flags;
  uint8_t pad[4];
};

struct SelfSegment {
  uint64_t flags;
  uint64_t offset;
  uint64_t compressed_size;
  uint64_t uncompressed_size;
};

bool elf_is_module(const uint8_t *data, size_t size);
bool elf_to_fself(const uint8_t *data, size_t size, std::vector<uint8_t> &self);

void sha256_digest(const uint8_t *data, size_t size, uint8_t digest[32]);
std::string sha256_hex(const uint8_t *data, size_t size);

}
