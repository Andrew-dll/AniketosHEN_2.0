/* Copyright (C) 2026 OnionHEN / LightningMods */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SHA1_DIGEST_SIZE 20
#define SHA1_HEX_SIZE 40

bool sha1_parse_hex(const char *hex, uint8_t digest[SHA1_DIGEST_SIZE]);
void sha1_hash(const uint8_t *data, size_t len,
               uint8_t digest[SHA1_DIGEST_SIZE]);

#ifdef __cplusplus
}
#endif
