#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>

#include "util_platform.h"

#ifdef __cplusplus
extern "C" {
#endif

#ifndef ANIKETOS_MAX_PATCH_BYTES
#define ANIKETOS_MAX_PATCH_BYTES 1024
#endif

#ifndef ANIKETOS_MAX_AUTHORS
#define ANIKETOS_MAX_AUTHORS 16
#endif
#ifndef ANIKETOS_AUTHOR_NAME_LEN
#define ANIKETOS_AUTHOR_NAME_LEN 64
#endif

#ifndef MODULE_INFO_MAX_SECTIONS
#define MODULE_INFO_MAX_SECTIONS UTIL_MODULE_INFO_MAX_SECTIONS
#endif

typedef struct {
  bool code_cave_reloc;
  bool absolute;
  bool is_asm;
  int section;
  uint64_t offset;
  size_t on_len;
  size_t off_len;
  uint8_t on[ANIKETOS_MAX_PATCH_BYTES];
  uint8_t off[ANIKETOS_MAX_PATCH_BYTES];
} aniketos_patch_t;

typedef struct {
  char name[128];
  char description[256];
  char module_name[128];
  bool enabled;
  size_t patch_count;
  size_t patch_capacity;
  aniketos_patch_t *patches;
} aniketos_cheat_entry_t;

typedef struct {
  char name[128];
  char process[128];
  size_t author_count;
  char authors[ANIKETOS_MAX_AUTHORS][ANIKETOS_AUTHOR_NAME_LEN];
  size_t cheat_count;
  size_t cheat_capacity;
  int master_code_id;
  pid_t last_applied_pid;
  aniketos_cheat_entry_t *cheats;
} aniketos_cheat_file_t;

void aniketos_cheat_file_clear(aniketos_cheat_file_t *f);
int aniketos_cheat_file_add_author(aniketos_cheat_file_t *f, const char *author);
int aniketos_cheat_file_ensure_cheat(aniketos_cheat_file_t *f);
int aniketos_cheat_entry_ensure_patch(aniketos_cheat_entry_t *e);

#ifdef __cplusplus
}
#endif
