/* Copyright (C) 2025 OnionHEN / LightningMods */

#pragma once

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

static inline bool aniketos_hijack_retry_should_stop(bool process_alive,
                                                     int attempt,
                                                     int max_attempts) {
  return !process_alive || attempt >= max_attempts;
}

#ifdef __cplusplus
}
#endif
