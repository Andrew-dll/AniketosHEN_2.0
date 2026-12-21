/* Copyright (C) 2026 OnionHEN / LightningMods */

#pragma once

#include <aniketos/distribution.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define ANIKETOSHEN_USER_DATA_DIR ANIKETOS_DIST_USER_DATA_ROOT
#define ANIKETOSHEN_CACHED_ELF ANIKETOS_DIST_USER_DATA_ROOT "/aniketoshen.elf"

bool bootstrap_cache_prepare_dir(void);
uint8_t *bootstrap_cache_load(const char *path, size_t expected_size,
                              const uint8_t *expected_digest,
                              size_t digest_size);
bool bootstrap_cache_commit(const char *path, const uint8_t *elf, size_t size);

#ifdef __cplusplus
}
#endif
