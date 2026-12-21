#pragma once

#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum aniketos_migrate_status {
  ANIKETOS_MIGRATE_NO_LEGACY = 0,
  ANIKETOS_MIGRATE_ALREADY_DONE,
  ANIKETOS_MIGRATE_COMPLETED,
  ANIKETOS_MIGRATE_FAILED,
  ANIKETOS_MIGRATE_BUSY,
  ANIKETOS_MIGRATE_GAVE_UP,
  ANIKETOS_MIGRATE_SKIPPED,
} aniketos_migrate_status;

#define ANIKETOS_MIGRATE_MAX_ATTEMPTS 3u
#define ANIKETOS_MIGRATE_MAX_FILES 30000u
#define ANIKETOS_MIGRATE_MAX_BYTES (1024ull * 1024ull * 1024ull)
#define ANIKETOS_MIGRATE_MAX_FILE_BYTES (128ull * 1024ull * 1024ull)
#define ANIKETOS_MIGRATE_DEFAULT_RESERVE_BYTES (2048ull * 1024ull * 1024ull)

#define ANIKETOS_MIGRATE_LOCK_NAME ".migrate.lock"
#define ANIKETOS_MIGRATE_ATTEMPTS_NAME ".migration_attempts"

typedef enum aniketos_migrate_config_status {
  ANIKETOS_MIGRATE_CONFIG_NONE = 0,
  ANIKETOS_MIGRATE_CONFIG_KEPT_EXISTING,
  ANIKETOS_MIGRATE_CONFIG_MIGRATED,
  ANIKETOS_MIGRATE_CONFIG_REJECTED,
  ANIKETOS_MIGRATE_CONFIG_FAILED,
} aniketos_migrate_config_status;

typedef bool (*aniketos_migrate_validate_fn)(const char *path, void *user);

typedef struct AniketosMigrateOptions {
  const char *legacy_root;
  const char *target_root;
  aniketos_migrate_validate_fn validate_config;
  void *validate_user;
  unsigned long long reserve_bytes;
} AniketosMigrateOptions;

typedef struct AniketosMigrateReport {
  aniketos_migrate_status status;
  aniketos_migrate_config_status config;
  unsigned files_copied;
  unsigned files_present;
  unsigned entries_skipped;
  unsigned files_too_large;
  unsigned directories_created;
  unsigned long long bytes_copied;
  unsigned files_to_copy;
  unsigned long long bytes_to_copy;
  unsigned long long bytes_available;
  unsigned attempt;
  bool final_attempt;
  int error;
  char detail[192];
} AniketosMigrateReport;

aniketos_migrate_status
aniketos_migrate_legacy_root(const AniketosMigrateOptions *options,
                             AniketosMigrateReport *report);

aniketos_migrate_status
aniketos_migrate_legacy_data(aniketos_migrate_validate_fn validate_config,
                             void *validate_user,
                             AniketosMigrateReport reports[2]);

bool aniketos_migrate_pending(const char *legacy_root, const char *target_root);

bool aniketos_migrate_config_text(const char *in, size_t in_len, char **out,
                                  size_t *out_len);

const char *aniketos_migrate_status_name(aniketos_migrate_status status);
const char *
aniketos_migrate_config_status_name(aniketos_migrate_config_status status);

#ifdef __cplusplus
}
#endif
