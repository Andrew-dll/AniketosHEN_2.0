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

#include "aniketos_backend/aniketos_self_image.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <elf.h>
#include <string>
#include <vector>

namespace aniketos::daemon::backend {
namespace {

constexpr uint16_t kSceDynamicType = 0xFE18;

constexpr uint64_t kPropSigned = 1ull << 2;
constexpr uint64_t kPropHasBlocks = 1ull << 11;
constexpr unsigned kPropBlockBitsShift = 12;
constexpr uint64_t kPropHasDigests = 1ull << 16;
constexpr unsigned kPropSegmentIndexShift = 20;

constexpr uint64_t kBlockBits = 2;
constexpr size_t kBlockSize = 0x4000;
constexpr size_t kDigestSize = 0x20;
constexpr size_t kMetaBlockSize = 80;
constexpr size_t kMetaFooterFlagOffset = 48;
constexpr size_t kSignatureSize = 0x100;
constexpr size_t kMaxInputSize = 0x10000000;

constexpr uint64_t kFakeAuthId = 0x3100000000000002;
constexpr uint64_t kFakeProgramType = 1;
constexpr uint64_t kFakeVersion = 0x03500000;
constexpr uint16_t kNpdrmBlockType = 3;
constexpr uint32_t kMetaFooterFlag = 0x10000;
constexpr uint16_t kSelfFlags = 0x22;

struct SelfExInfo {
  uint64_t authid;
  uint64_t type;
  uint64_t app_version;
  uint64_t fw_version;
  uint8_t digest[kDigestSize];
};

struct SelfNpdrmBlock {
  uint16_t type;
  uint8_t pad[14];
  uint8_t content_id[19];
  uint8_t random_pad[13];
};

static_assert(sizeof(SelfHeader) == 0x20 && sizeof(SelfSegment) == 0x20 &&
              sizeof(SelfExInfo) == 0x40 && sizeof(SelfNpdrmBlock) == 0x30);

size_t align16(size_t value) {
  return (value + 15) & ~static_cast<size_t>(15);
}

bool fits_within(uint64_t offset, uint64_t length, size_t size) {
  return offset <= size && length <= size - offset;
}

bool parse_elf(const uint8_t *data, size_t size, Elf64_Ehdr &elf_header,
               std::vector<Elf64_Phdr> &program_headers) {
  if (!data || !fits_within(0, sizeof(elf_header), size))
    return false;

  memcpy(&elf_header, data, sizeof(elf_header));

  const bool has_program_headers = elf_header.e_phnum != 0;
  const size_t program_header_bytes =
      static_cast<size_t>(elf_header.e_phnum) * sizeof(Elf64_Phdr);

  if (memcmp(elf_header.e_ident, ELFMAG, SELFMAG) != 0 ||
      elf_header.e_ident[EI_CLASS] != ELFCLASS64 ||
      (has_program_headers &&
       (elf_header.e_phentsize != sizeof(Elf64_Phdr) ||
        elf_header.e_phoff < sizeof(Elf64_Ehdr))) ||
      !fits_within(elf_header.e_phoff, program_header_bytes, size))
    return false;

  program_headers.resize(elf_header.e_phnum);
  if (!program_headers.empty())
    memcpy(program_headers.data(), data + elf_header.e_phoff,
           program_header_bytes);

  return true;
}

constexpr uint32_t kRoundConstants[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1,
    0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3,
    0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786,
    0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147,
    0x06ca6351, 0x14292967, 0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13,
    0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b,
    0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a,
    0x5b9cca4f, 0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208,
    0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};

uint32_t rotate_right(uint32_t value, unsigned amount) {
  return (value >> amount) | (value << (32 - amount));
}

void sha256_compress(uint32_t state[8], const uint8_t *block) {
  uint32_t schedule[64];

  for (size_t i = 0; i < 16; ++i) {
    schedule[i] = static_cast<uint32_t>(block[i * 4]) << 24 |
                  static_cast<uint32_t>(block[i * 4 + 1]) << 16 |
                  static_cast<uint32_t>(block[i * 4 + 2]) << 8 |
                  static_cast<uint32_t>(block[i * 4 + 3]);
  }

  for (size_t i = 16; i < 64; ++i) {
    const uint32_t sigma0 = rotate_right(schedule[i - 15], 7) ^
                            rotate_right(schedule[i - 15], 18) ^
                            (schedule[i - 15] >> 3);
    const uint32_t sigma1 = rotate_right(schedule[i - 2], 17) ^
                            rotate_right(schedule[i - 2], 19) ^
                            (schedule[i - 2] >> 10);

    schedule[i] = schedule[i - 16] + sigma0 + schedule[i - 7] + sigma1;
  }

  uint32_t working[8];
  memcpy(working, state, sizeof(working));

  for (size_t i = 0; i < 64; ++i) {
    const uint32_t sum1 = rotate_right(working[4], 6) ^
                          rotate_right(working[4], 11) ^
                          rotate_right(working[4], 25);
    const uint32_t choose =
        (working[4] & working[5]) ^ (~working[4] & working[6]);
    const uint32_t temp1 = working[7] + sum1 + choose + kRoundConstants[i] +
                           schedule[i];
    const uint32_t sum0 = rotate_right(working[0], 2) ^
                          rotate_right(working[0], 13) ^
                          rotate_right(working[0], 22);
    const uint32_t majority = (working[0] & working[1]) ^
                              (working[0] & working[2]) ^
                              (working[1] & working[2]);
    const uint32_t temp2 = sum0 + majority;

    memmove(working + 1, working, 7 * sizeof(uint32_t));

    working[4] += temp1;
    working[0] = temp1 + temp2;
  }

  for (size_t i = 0; i < 8; ++i)
    state[i] += working[i];
}

}

void sha256_digest(const uint8_t *data, size_t size, uint8_t digest[32]) {
  uint32_t state[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
                       0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
  size_t processed = 0;

  for (; size - processed >= 64; processed += 64)
    sha256_compress(state, data + processed);

  const size_t remaining = size - processed;
  uint8_t tail[128]{};

  if (remaining != 0)
    memcpy(tail, data + processed, remaining);

  tail[remaining] = 0x80;

  const size_t tail_size = remaining < 56 ? 64 : 128;
  const uint64_t bit_length = static_cast<uint64_t>(size) * 8;

  for (size_t i = 0; i < 8; ++i)
    tail[tail_size - 1 - i] = static_cast<uint8_t>(bit_length >> (8 * i));

  for (size_t offset = 0; offset < tail_size; offset += 64)
    sha256_compress(state, tail + offset);

  for (size_t i = 0; i < kDigestSize; ++i)
    digest[i] = static_cast<uint8_t>(state[i / 4] >> (24 - 8 * (i % 4)));
}

std::string sha256_hex(const uint8_t *data, size_t size) {
  static constexpr char kHexDigits[] = "0123456789abcdef";
  uint8_t digest[32];

  sha256_digest(data, size, digest);

  std::string hex(sizeof(digest) * 2, '\0');

  for (size_t i = 0; i < sizeof(digest); ++i) {
    hex[i * 2] = kHexDigits[digest[i] >> 4];
    hex[i * 2 + 1] = kHexDigits[digest[i] & 0x0f];
  }

  return hex;
}

bool elf_is_module(const uint8_t *data, size_t size) {
  Elf64_Ehdr elf_header;
  std::vector<Elf64_Phdr> program_headers;

  if (!parse_elf(data, size, elf_header, program_headers))
    return false;

  if (elf_header.e_type == kSceDynamicType)
    return true;

  for (const Elf64_Phdr &header : program_headers) {
    if (header.p_type == kSceDynlibData)
      return true;
  }

  return false;
}

bool elf_to_fself(const uint8_t *data, size_t size,
                  std::vector<uint8_t> &self) {
  Elf64_Ehdr elf_header;
  std::vector<Elf64_Phdr> program_headers;

  self.clear();

  if (size > kMaxInputSize ||
      !parse_elf(data, size, elf_header, program_headers))
    return false;

  std::vector<size_t> included_segments;
  const Elf64_Phdr *version_header = nullptr;

  for (size_t i = 0; i < program_headers.size(); ++i) {
    const Elf64_Phdr &segment = program_headers[i];

    if (!fits_within(segment.p_offset, segment.p_filesz, size))
      return false;

    if (segment.p_type == kSceVersion && segment.p_filesz != 0)
      version_header = &segment;

    if (segment.p_type == PT_LOAD || segment.p_type == kSceRelro ||
        segment.p_type == kSceDynlibData || segment.p_type == kSceComment)
      included_segments.push_back(i);
  }

  const size_t entry_count = included_segments.size() * 2;
  const size_t program_header_end =
      elf_header.e_phoff + program_headers.size() * sizeof(Elf64_Phdr);
  const size_t elf_header_size = align16(std::max<size_t>(
      std::max<size_t>(sizeof(Elf64_Ehdr), elf_header.e_ehsize),
      program_header_end));
  const size_t elf_offset =
      sizeof(SelfHeader) + entry_count * sizeof(SelfSegment);
  const size_t header_size = elf_offset + elf_header_size +
                             sizeof(SelfExInfo) + sizeof(SelfNpdrmBlock);
  const size_t metadata_size =
      (entry_count + 1) * kMetaBlockSize + kSignatureSize;

  if (header_size > UINT16_MAX || metadata_size > UINT16_MAX)
    return false;

  std::vector<SelfSegment> entries(entry_count);
  size_t data_offset = header_size + metadata_size;

  for (size_t i = 0; i < included_segments.size(); ++i) {
    const Elf64_Phdr &segment = program_headers[included_segments[i]];
    SelfSegment &digest_entry = entries[i * 2];
    SelfSegment &segment_entry = entries[i * 2 + 1];
    const size_t digest_bytes =
        (segment.p_filesz + kBlockSize - 1) / kBlockSize * kDigestSize;

    digest_entry.flags =
        kPropSigned | kPropHasDigests |
        (static_cast<uint64_t>(i * 2 + 1) << kPropSegmentIndexShift);
    digest_entry.offset = data_offset;
    digest_entry.compressed_size = digest_entry.uncompressed_size =
        digest_bytes;
    data_offset = align16(data_offset + digest_bytes);

    segment_entry.flags =
        kPropSigned | kPropHasBlocks |
        (static_cast<uint64_t>(kBlockBits) << kPropBlockBitsShift) |
        (static_cast<uint64_t>(included_segments[i])
         << kPropSegmentIndexShift);
    segment_entry.offset = data_offset;
    segment_entry.compressed_size = segment_entry.uncompressed_size =
        segment.p_filesz;
    data_offset = align16(data_offset + segment.p_filesz);
  }

  const size_t self_size = data_offset;
  const size_t version_size = version_header ? version_header->p_filesz : 0;

  self.assign(self_size + version_size, 0);

  uint8_t *output = self.data();

  SelfHeader self_header{};

  self_header.magic = kOrbisMagic;
  self_header.mode = 1;
  self_header.endian = 1;
  self_header.attributes = 0x12;
  self_header.key_type = 0x101;
  self_header.header_size = static_cast<uint16_t>(header_size);
  self_header.metadata_size = static_cast<uint16_t>(metadata_size);
  self_header.file_size = self_size;
  self_header.segment_count = static_cast<uint16_t>(entry_count);
  self_header.flags = kSelfFlags;

  memcpy(output, &self_header, sizeof(self_header));

  if (!entries.empty())
    memcpy(output + sizeof(self_header), entries.data(),
           entries.size() * sizeof(SelfSegment));

  Elf64_Ehdr embedded_elf = elf_header;
  embedded_elf.e_shnum = 0;

  uint8_t *embedded = output + elf_offset;
  memcpy(embedded, &embedded_elf, sizeof(embedded_elf));

  if (!program_headers.empty())
    memcpy(embedded + elf_header.e_phoff, program_headers.data(),
           program_headers.size() * sizeof(Elf64_Phdr));

  SelfExInfo ex_info{};

  ex_info.authid = kFakeAuthId;
  ex_info.type = kFakeProgramType;
  ex_info.app_version = kFakeVersion;
  ex_info.fw_version = kFakeVersion;
  sha256_digest(data, size, ex_info.digest);

  uint8_t *after_elf = embedded + elf_header_size;
  memcpy(after_elf, &ex_info, sizeof(ex_info));

  SelfNpdrmBlock npdrm{};

  npdrm.type = kNpdrmBlockType;
  memcpy(after_elf + sizeof(ex_info), &npdrm, sizeof(npdrm));

  uint8_t *metadata_footer =
      output + header_size + entry_count * kMetaBlockSize;
  memcpy(metadata_footer + kMetaFooterFlagOffset, &kMetaFooterFlag,
         sizeof(kMetaFooterFlag));

  for (size_t i = 0; i < included_segments.size(); ++i) {
    const Elf64_Phdr &segment = program_headers[included_segments[i]];

    if (segment.p_filesz != 0)
      memcpy(output + entries[i * 2 + 1].offset, data + segment.p_offset,
             segment.p_filesz);
  }

  if (version_header != nullptr)
    memcpy(output + self_size, data + version_header->p_offset,
           version_header->p_filesz);

  return true;
}

}
