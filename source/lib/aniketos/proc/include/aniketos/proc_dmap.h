/* Copyright (C) 2026 OnionHEN / LightningMods */

#pragma once

#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>

struct aniketos_proc_dmap_ctx {
  pid_t pid;
  uint64_t cr3;
  uint64_t dmap;
};

#ifdef __cplusplus
extern "C" {
#endif

int aniketos_proc_copyout(pid_t pid, uint64_t va, void *dst, size_t n);
int aniketos_proc_copyin(pid_t pid, uint64_t va, const void *src, size_t n);
int aniketos_proc_dmap_init(pid_t pid, struct aniketos_proc_dmap_ctx *ctx);
int aniketos_proc_translate(const struct aniketos_proc_dmap_ctx *ctx,
                            uint64_t va, uint64_t *phys,
                            uint64_t *phys_limit);
int aniketos_proc_copyout_phys(const struct aniketos_proc_dmap_ctx *ctx,
                               uint64_t phys, void *dst, size_t n);

#ifdef __cplusplus
}
#endif
