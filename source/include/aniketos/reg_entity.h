/* Copyright (C) 2025 OnionHEN / LightningMods */
#pragma once

#include <limits.h>

#ifdef __cplusplus
extern "C" {
#endif

static inline int aniketos_reg_entity_number(int slot, int base, int fallback) {
  const int max_slot = 16;
  const int slot_stride = 65536;
  if (slot < 1 || slot > max_slot)
    return fallback;
  const int offset = (slot - 1) * slot_stride;
  if (base > INT_MAX - offset)
    return fallback;
  return base + offset;
}

#ifdef __cplusplus
}
#endif
