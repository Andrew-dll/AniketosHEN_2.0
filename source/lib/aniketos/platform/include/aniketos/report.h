#pragma once

#include <aniketos/distribution.h>

#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define ANIKETOS_REPORT_DIR ANIKETOS_DIST_DATA_ROOT "/reports"
#define ANIKETOS_REPORT_MAX_BYTES (12u * 1024u)
#define ANIKETOS_REPORT_MAX_FILES 16u
#define ANIKETOS_REPORT_MAGIC ANIKETOS_DIST_NAME " report v1"

size_t aniketos_report_sanitize(const char *in, size_t in_len, char *out,
                                size_t out_cap, const char *const *words);

bool aniketos_report_write(const char *dir, const char *kind, const char *build,
                           const char *body);

bool aniketos_report_is_file_name(const char *name);

typedef enum AniketosReportRead {
  ANIKETOS_REPORT_READ_OK,
  ANIKETOS_REPORT_READ_NOT_OURS,
  ANIKETOS_REPORT_READ_FAILED,
} AniketosReportRead;

AniketosReportRead aniketos_report_read(const char *path, char *out,
                                        size_t *length);

size_t aniketos_report_append_tail(char *out, size_t out_cap, const char *label,
                                   const char *path, size_t max_bytes);

#ifdef __cplusplus
}
#endif
