/* Copyright (C) 2026 OnionHEN / LightningMods */

#pragma once

#include "sha1.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
  BOOTSTRAP_PAYLOAD_OK = 0,
  BOOTSTRAP_PAYLOAD_INVALID,
  BOOTSTRAP_PAYLOAD_NOMEM,
  BOOTSTRAP_PAYLOAD_LZMA,
} bootstrap_payload_status;

size_t bootstrap_payload_expected_size(void);
bool bootstrap_payload_expected_sha1(uint8_t digest[SHA1_DIGEST_SIZE]);
bootstrap_payload_status bootstrap_payload_decompress(uint8_t **out,
                                                      size_t *out_size);

#ifdef __cplusplus
}
#endif
