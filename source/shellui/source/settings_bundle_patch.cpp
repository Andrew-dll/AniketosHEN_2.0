/* Copyright (C) 2025 OnionHEN / LightningMods

This program is free software; you can redistribute it and/or modify it
under the terms of the GNU General Public License as published by the
Free Software Foundation; either version 3, or (at your option) any
later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the GNU
General Public License for more details. */

#include "settings_bundle_patch.hpp"

#include "x5guard/diag.hpp"
#include <aniketos/debug_settings_route_policy.hpp>
#include <sha1.hpp>

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace {

constexpr unsigned char kHermesMagic[] = {0xc6, 0x1f, 0xbc, 0x03,
                                          0xc1, 0x03, 0x19, 0x1f};
constexpr unsigned char kLegacyBundleMagic[] = {0xe5, 0xd1, 0x0b, 0xfb};
constexpr unsigned char kRnpsMagic[] = {'R', 'N', 'P', 'S',
                                        'H', 'E', 'D', 'R'};
constexpr size_t kRnpsPayloadOffsetField = 0x1c;
constexpr size_t kRnpsFallbackPayloadOffset = 0xb20;
constexpr size_t kLegacyAlternatePayloadOffset = 0xb30;
constexpr size_t kHbcSourceHashOffset = 0x0c;
constexpr size_t kHbcFileLengthOffset = 0x20;
constexpr size_t kHbcFooterSha1Size = 20;
constexpr size_t kMaxHermesHeaderScan = 0x2000;

struct BundleView {
  unsigned char *data;
  size_t size;
};

struct LegacySettingsProfile {
  size_t payload_size;
  size_t label_offset;
  size_t icon_offset;
};

constexpr LegacySettingsProfile kLegacySettingsProfiles[] = {
    {0x457210, 0x21142c, 0x2379d6},
    {0x483280, 0x234a17, 0x24db26},
    {0x483fc0, 0x234f2d, 0x24e03c},
    {0x4b8770, 0x242d07, 0x25c1dc},
    {0x4b8ac0, 0x2436c2, 0x25cb97},
    {0x4b9e50, 0x243cfa, 0x25d1cf},
    {0x5524a0, 0x27f5dc, 0x299152},
    {0x555280, 0x280ac0, 0x29a636},
    {0x5e7540, 0x2babdf, 0x2d5634},
    {0x5e7940, 0x2babdf, 0x2d5634},
    {0x5e9d20, 0x2bac8c, 0x2d56e1},
    {0x64bb80, 0x2e75c9, 0x302a6f},
    {0x654af0, 0x2e62fd, 0x3017a3},
    {0x6561e0, 0x2e6e72, 0x302318},
};

constexpr unsigned char kLegacyOldLabel[] = {
    0xe2, 0x98, 0x85, 'D', 'e', 'b', 'u', 'g', ' ', 'S', 'e', 't', 't', 'i',
    'n', 'g', 's'};
constexpr unsigned char kLegacyNewLabel[] = {
    0xe2, 0x98, 0x85, 'A', 'n', 'i', 'k', 'e', 't', 'o', 's', ' ', 'T', 'o',
    'o', 'l', 's'};
constexpr unsigned char kLegacyOldIcon[] = {
    'i', 'c', 'o', 'n', '_', 's', 'e', 't', 't', 'i', 'n', 'g'};

constexpr unsigned char kHermesOldLabel[] = {
    0x05, 0x26, 'D', 0x00, 'e', 0x00, 'b', 0x00, 'u', 0x00,
    'g',  0x00, ' ', 0x00, 'S', 0x00, 'e', 0x00, 't', 0x00,
    't',  0x00, 'i', 0x00, 'n', 0x00, 'g', 0x00, 's', 0x00,
};
constexpr unsigned char kHermesNewLabel[] = {
    0x05, 0x26, 'A', 0x00, 'n', 0x00, 'i', 0x00, 'k', 0x00,
    'e',  0x00, 't', 0x00, 'o', 0x00, 's', 0x00, ' ', 0x00,
    'T',  0x00, 'o', 0x00, 'o', 0x00, 'l', 0x00, 's', 0x00,
};

static_assert(sizeof(kLegacyOldLabel) == sizeof(kLegacyNewLabel));
static_assert(sizeof(kHermesOldLabel) == sizeof(kHermesNewLabel));

bool range_contains(size_t size, size_t offset, size_t length) {
  return offset <= size && length <= size - offset;
}

uint32_t read_u32le(const unsigned char *data) {
  return static_cast<uint32_t>(data[0]) |
         (static_cast<uint32_t>(data[1]) << 8) |
         (static_cast<uint32_t>(data[2]) << 16) |
         (static_cast<uint32_t>(data[3]) << 24);
}

bool bytes_at(const BundleView &bundle, size_t offset,
              const unsigned char *expected, size_t length) {
  return range_contains(bundle.size, offset, length) &&
         std::memcmp(bundle.data + offset, expected, length) == 0;
}

bool contains(const BundleView &bundle, const void *needle, size_t needle_size) {
  if (!needle || needle_size == 0 || needle_size > bundle.size)
    return false;
  const unsigned char *needle_bytes =
      reinterpret_cast<const unsigned char *>(needle);
  for (size_t i = 0; i + needle_size <= bundle.size; ++i) {
    if (std::memcmp(bundle.data + i, needle_bytes, needle_size) == 0)
      return true;
  }
  return false;
}

bool locate_hermes_payload(unsigned char *buffer, size_t size, BundleView *out) {
  const size_t scan_size =
      size < kMaxHermesHeaderScan ? size : kMaxHermesHeaderScan;
  for (size_t offset = 0; offset + sizeof(kHermesMagic) <= scan_size; ++offset) {
    if (std::memcmp(buffer + offset, kHermesMagic, sizeof(kHermesMagic)) == 0) {
      *out = {buffer + offset, size - offset};
      return true;
    }
  }
  return false;
}

bool legacy_payload_at(unsigned char *buffer, size_t size, size_t offset,
                       BundleView *out) {
  if (!range_contains(size, offset, sizeof(kLegacyBundleMagic)) ||
      std::memcmp(buffer + offset, kLegacyBundleMagic,
                  sizeof(kLegacyBundleMagic)) != 0)
    return false;
  *out = {buffer + offset, size - offset};
  return true;
}

bool locate_legacy_payload(unsigned char *buffer, size_t size, BundleView *out) {
  if (legacy_payload_at(buffer, size, 0, out))
    return true;
  if (!range_contains(size, 0, sizeof(kRnpsMagic)) ||
      std::memcmp(buffer, kRnpsMagic, sizeof(kRnpsMagic)) != 0)
    return false;

  size_t declared_offset = 0;
  if (range_contains(size, kRnpsPayloadOffsetField, sizeof(uint32_t)))
    declared_offset = read_u32le(buffer + kRnpsPayloadOffsetField);
  const size_t candidates[] = {declared_offset, kRnpsFallbackPayloadOffset,
                               kLegacyAlternatePayloadOffset};
  for (size_t offset : candidates) {
    if (offset > 0 && legacy_payload_at(buffer, size, offset, out))
      return true;
  }
  return false;
}

const LegacySettingsProfile *find_legacy_profile(const BundleView &payload) {
  for (const LegacySettingsProfile &profile : kLegacySettingsProfiles) {
    if (payload.size == profile.payload_size &&
        (bytes_at(payload, profile.label_offset, kLegacyOldLabel,
                  sizeof(kLegacyOldLabel)) ||
         bytes_at(payload, profile.label_offset, kLegacyNewLabel,
                  sizeof(kLegacyNewLabel))) &&
        bytes_at(payload, profile.icon_offset, kLegacyOldIcon,
                 sizeof(kLegacyOldIcon)))
      return &profile;
  }
  return nullptr;
}

void apply_equal_length_patch(const BundleView &bundle, size_t offset,
                              const unsigned char *stock,
                              const unsigned char *replacement, size_t size) {
  if (bytes_at(bundle, offset, stock, size))
    std::memcpy(bundle.data + offset, replacement, size);
}

int replace_all(const BundleView &bundle, const unsigned char *stock,
                const unsigned char *replacement, size_t size) {
  int count = 0;
  for (size_t offset = 0; offset + size <= bundle.size; ++offset) {
    if (std::memcmp(bundle.data + offset, stock, size) == 0) {
      std::memcpy(bundle.data + offset, replacement, size);
      offset += size - 1;
      ++count;
    }
  }
  return count;
}

bool validate_hermes_settings(const BundleView &hbc, size_t *file_length) {
  constexpr char kSettingsUriPrefix[] = "pssettings:play";
  constexpr char kDebugSettingsFunction[] = "debug_settings";
  if (!range_contains(hbc.size, kHbcFileLengthOffset, sizeof(uint32_t)) ||
      !range_contains(hbc.size, kHbcSourceHashOffset,
                      aniketos::debug_settings_route::kSourceHashLength))
    return false;

  const uint32_t declared_length =
      read_u32le(hbc.data + kHbcFileLengthOffset);
  const size_t minimum_length =
      kHbcFileLengthOffset + sizeof(uint32_t) + kHbcFooterSha1Size;
  if (declared_length < minimum_length || declared_length > hbc.size)
    return false;
  const BundleView declared{hbc.data, declared_length};
  if (!contains(declared, kSettingsUriPrefix, sizeof(kSettingsUriPrefix) - 1) ||
      !contains(declared, kDebugSettingsFunction,
                sizeof(kDebugSettingsFunction) - 1))
    return false;

  *file_length = declared_length;
  return true;
}

void update_hermes_footer_sha1(const BundleView &hbc, size_t file_length) {
  const size_t footer_offset = file_length - kHbcFooterSha1Size;
  SHA1_CTX context;
  SHA1Init(&context);
  SHA1Update(&context, hbc.data, static_cast<uint32_t>(footer_offset));
  SHA1Final(hbc.data + footer_offset, &context);
}

}

void patch_settings_bundle(unsigned char *buffer, int size) {
  if (!buffer || size <= 0)
    return;

  BundleView legacy = {};
  if (locate_legacy_payload(buffer, static_cast<size_t>(size), &legacy)) {
    const LegacySettingsProfile *profile = find_legacy_profile(legacy);
    if (!profile) {
      if (contains(legacy, kLegacyOldLabel, sizeof(kLegacyOldLabel)) ||
          contains(legacy, kLegacyNewLabel, sizeof(kLegacyNewLabel))) {
        (void)X5Guard::Diag::Note(
            X5Guard::Diag::Kind::Pattern, "legacy Settings bundle profile",
            false, "no profile matches this Settings bundle", "SettingsPatch");
      }
      return;
    }
    if (!X5Guard::Diag::Note(X5Guard::Diag::Kind::Pattern,
                             "legacy Settings bundle profile", true,
                             "no profile matches this Settings bundle",
                             "SettingsPatch"))
      return;
    apply_equal_length_patch(legacy, profile->label_offset, kLegacyOldLabel,
                             kLegacyNewLabel, sizeof(kLegacyOldLabel));
    return;
  }

  BundleView hbc = {};
  size_t file_length = 0;
  if (!locate_hermes_payload(buffer, static_cast<size_t>(size), &hbc) ||
      !validate_hermes_settings(hbc, &file_length))
    return;

  const BundleView declared{hbc.data, file_length};
  const int replaced =
      replace_all(declared, kHermesOldLabel, kHermesNewLabel,
                  sizeof(kHermesOldLabel));
  if (replaced != 0)
    update_hermes_footer_sha1(declared, file_length);
}
