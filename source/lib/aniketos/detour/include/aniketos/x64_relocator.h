/* Copyright (C) 2026 OnionHEN */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum aniketos_x64_relocate_error {
  ANIKETOS_X64_RELOCATE_OK = 0,
  ANIKETOS_X64_RELOCATE_INVALID_ARGUMENT,
  ANIKETOS_X64_RELOCATE_DECODE_ERROR,
  ANIKETOS_X64_RELOCATE_TOO_MANY_INSTRUCTIONS,
  ANIKETOS_X64_RELOCATE_OUTPUT_TOO_SMALL,
  ANIKETOS_X64_RELOCATE_UNSUPPORTED_RELATIVE,
  ANIKETOS_X64_RELOCATE_INTERNAL_TARGET_NOT_BOUNDARY,
  ANIKETOS_X64_RELOCATE_RIP_DISPLACEMENT_OUT_OF_RANGE,
};

struct aniketos_x64_relocate_result {
  size_t source_size;
  size_t trampoline_size;
  size_t error_offset;
  enum aniketos_x64_relocate_error error;
};

#define ANIKETOS_X64_TRAMPOLINE_CAPACITY 256u

bool aniketos_x64_relocate(const uint8_t *source, uintptr_t source_address,
                           uint8_t *destination,
                           uintptr_t destination_address,
                           size_t min_source_size,
                           size_t destination_capacity,
                           struct aniketos_x64_relocate_result *result);

const char *aniketos_x64_relocate_error_string(
    enum aniketos_x64_relocate_error error);

#ifdef __cplusplus
}
#endif
