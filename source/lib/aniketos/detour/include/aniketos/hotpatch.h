/* Copyright (C) 2026 OnionHEN */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define ANIKETOS_X64_ABSOLUTE_JUMP_SIZE 14u
#define ANIKETOS_X64_ATOMIC_PATCH_SIZE 16u

struct aniketos_x64_atomic_patch {
  uint8_t expected[ANIKETOS_X64_ATOMIC_PATCH_SIZE];
  uint8_t desired[ANIKETOS_X64_ATOMIC_PATCH_SIZE];
};

bool aniketos_x64_build_atomic_patch(
    uintptr_t target_address,
    const uint8_t current[ANIKETOS_X64_ATOMIC_PATCH_SIZE],
    uintptr_t destination,
    struct aniketos_x64_atomic_patch *patch);

#ifdef __cplusplus
}
#endif
