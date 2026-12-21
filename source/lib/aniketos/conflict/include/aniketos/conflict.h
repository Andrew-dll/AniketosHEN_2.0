/* Copyright (C) 2026 OnionHEN / LightningMods */
#pragma once

#include <stddef.h>
#include <sys/types.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef pid_t (*aniketos_conflict_find_pid_fn)(const char *name);

typedef struct AniketosConflictStrategy {
  const char *family;
  const char *const *proc_names;
} AniketosConflictStrategy;

const AniketosConflictStrategy *aniketos_conflict_strategies(size_t *out_count);

const char *aniketos_conflict_scan(const AniketosConflictStrategy *strategies,
                                   size_t count,
                                   aniketos_conflict_find_pid_fn find_pid);

const char *aniketos_conflict_detect_with(aniketos_conflict_find_pid_fn find_pid);

const char *aniketos_conflict_detect(void);

#ifdef __cplusplus
}
#endif
