#pragma once

#include <aniketos/distribution.h>
#include <stddef.h>

#ifndef ANIKETOS_DATA_ROOT
#define ANIKETOS_DATA_ROOT ANIKETOS_DIST_DATA_ROOT
#endif
#ifndef ANIKETOS_CHEATS_DIR
#define ANIKETOS_CHEATS_DIR ANIKETOS_DATA_ROOT "/cheats"
#endif

#ifndef ANIKETOS_CHEAT_TITLE_ID_LEN
#define ANIKETOS_CHEAT_TITLE_ID_LEN 32
#endif
#ifndef ANIKETOS_CHEAT_VERSION_LEN
#define ANIKETOS_CHEAT_VERSION_LEN 64
#endif
#ifndef ANIKETOS_CHEAT_PROCESS_LEN
#define ANIKETOS_CHEAT_PROCESS_LEN 128
#endif
#ifndef ANIKETOS_CHEAT_SOURCE_ID_LEN
#define ANIKETOS_CHEAT_SOURCE_ID_LEN 16
#endif
#ifndef ANIKETOS_CHEAT_SUFFIX_LEN
#define ANIKETOS_CHEAT_SUFFIX_LEN 128
#endif

#ifdef __cplusplus
extern "C" {
#endif

typedef struct aniketos_cheat_filename {
  char title_id[ANIKETOS_CHEAT_TITLE_ID_LEN];
  char version[ANIKETOS_CHEAT_VERSION_LEN];
  char process[ANIKETOS_CHEAT_PROCESS_LEN];
  char source_id[ANIKETOS_CHEAT_SOURCE_ID_LEN];
  char suffix[ANIKETOS_CHEAT_SUFFIX_LEN];
  int extension_rank;
} aniketos_cheat_filename_t;

const char *aniketos_cheat_extension_for_rank(int rank);
int aniketos_cheat_extension_rank(const char *name, size_t *extension_start);
int aniketos_cheat_match_ext(const char *name, char *ext_out,
                             size_t ext_out_size);
int aniketos_cheat_parse_filename(const char *filename,
                                  aniketos_cheat_filename_t *out);
int aniketos_cheat_is_source_id(const char *value);
int aniketos_cheat_is_eboot_process(const char *process);
int aniketos_cheat_is_legacy_eboot_alias(const char *suffix);
int aniketos_cheat_filename_compatible(const aniketos_cheat_filename_t *parts,
                                       const char *process);
int aniketos_cheat_filename_compare(const aniketos_cheat_filename_t *lhs,
                                    const char *lhs_name,
                                    const aniketos_cheat_filename_t *rhs,
                                    const char *rhs_name);
void aniketos_cheat_normalize_filename_token(const char *value, char *out,
                                             size_t out_size);
void aniketos_cheat_normalize_version(const char *version, char *out,
                                      size_t out_size);

typedef void (*aniketos_cheat_progress_fn)(size_t completed, size_t total,
                                           void *user);
typedef int (*aniketos_cheat_cancel_fn)(void *user);

enum aniketos_cheat_flatten_result {
  ANIKETOS_CHEAT_FLATTEN_OK = 0,
  ANIKETOS_CHEAT_FLATTEN_ERROR = -1,
  ANIKETOS_CHEAT_FLATTEN_CANCELLED = 1,
};

int aniketos_cheat_flatten_install_tree_cancellable(
    const char *root, aniketos_cheat_progress_fn progress, void *progress_user,
    aniketos_cheat_cancel_fn should_cancel, void *cancel_user);

#ifdef __cplusplus
}
#endif
