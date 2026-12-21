/* Copyright (C) 2026 OnionHEN */

#pragma once

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
  ANIKETOS_INJECT_ATTACH = 0,
  ANIKETOS_INJECT_LOAD,
  ANIKETOS_INJECT_BOOTSTRAP,
  ANIKETOS_INJECT_THREAD,
  ANIKETOS_INJECT_DONE,
} aniketos_inject_stage;

static inline bool aniketos_inject_failure_retryable(
    aniketos_inject_stage stage) {
  return stage < ANIKETOS_INJECT_THREAD;
}

static inline const char *aniketos_inject_stage_name(
    aniketos_inject_stage stage) {
  switch (stage) {
  case ANIKETOS_INJECT_ATTACH:
    return "attach";
  case ANIKETOS_INJECT_LOAD:
    return "ELF load";
  case ANIKETOS_INJECT_BOOTSTRAP:
    return "bootstrap";
  case ANIKETOS_INJECT_THREAD:
    return "thread start";
  case ANIKETOS_INJECT_DONE:
    return "done";
  }
  return "?";
}

#ifdef __cplusplus
}
#endif
