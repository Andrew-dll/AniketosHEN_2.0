/* Copyright (C) 2025 OnionHEN / LightningMods */

#pragma once

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct aniketos_frame aniketos_frame_t;

struct aniketos_frame {
  aniketos_frame_t *next;
  uintptr_t addr;
};

static __attribute__((naked, unused)) aniketos_frame_t *
aniketos_frame_head(void) {
  __asm__ volatile("mov %rbp, %rax\n"
                   "ret\n");
}

static inline aniketos_frame_t *aniketos_current_frame(void) {
  aniketos_frame_t *head = aniketos_frame_head();
  return head != NULL ? head->next : NULL;
}

#ifdef __cplusplus
}
#endif
