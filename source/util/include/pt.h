/* Copyright (C) 2024–2025 John Törnblom / OnionHEN */

#pragma once

#include <aniketos/pt.h>

#ifdef __cplusplus
extern "C" {
#endif

static inline int pt_attach_proc(pid_t pid) { return pt_attach(pid); }

static inline int pt_detach_proc(pid_t pid, int sig) {
  return pt_detach(pid, sig);
}

#ifdef __cplusplus
}
#endif
