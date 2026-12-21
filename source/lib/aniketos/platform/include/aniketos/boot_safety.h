#pragma once

#include <aniketos/distribution.h>
#include <aniketos/system_tmp.h>

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

#define ANIKETOS_BOOT_LOCK_PATH ANIKETOS_SYSTEM_TMP_ROOT "/bootstrap.lock"
#define ANIKETOS_BOOT_LOCK_FALLBACK_PORT 9047
#define ANIKETOS_BOOT_SESSION_PATH ANIKETOS_SYSTEM_TMP_ROOT "/boot_session"
#define ANIKETOS_BOOT_STATE_PATH ANIKETOS_DIST_DATA_ROOT "/.boot_state"
#define ANIKETOS_BOOT_STEP_MAX 96
#define ANIKETOS_BOOT_RUNNING_AFTER_SECONDS 90

typedef enum aniketos_boot_level {
  ANIKETOS_BOOT_NORMAL = 0,
  ANIKETOS_BOOT_SAFE = 1,
  ANIKETOS_BOOT_MINIMAL = 2,
  ANIKETOS_BOOT_RECOVERY = 3,
} aniketos_boot_level;

typedef struct AniketosBootGuard {
  aniketos_boot_level level;
  aniketos_boot_level previous;
  bool previous_unfinished;
  bool previous_rebooted;
  bool previous_ended;
  long long previous_began_uptime;
  long long previous_began_time;
  char previous_step[ANIKETOS_BOOT_STEP_MAX];
  long long previous_step_uptime;
} AniketosBootGuard;

enum {
  ANIKETOS_INSTANCE_LOCK_BUSY = -1,
  ANIKETOS_INSTANCE_LOCK_UNAVAILABLE = -2,
};

int aniketos_instance_lock_acquire(const char *path);
bool aniketos_instance_lock_busy(const char *path);
bool aniketos_boot_guard_begin(const char *state_path, const char *session_path,
                               AniketosBootGuard *out);
bool aniketos_boot_guard_mark_running(const char *state_path);
bool aniketos_boot_guard_mark_step(const char *state_path, const char *step);
bool aniketos_boot_guard_mark_ended(const char *state_path);
bool aniketos_boot_guard_previous_cut_short(const char *state_path,
                                            const char *session_path);
const char *aniketos_boot_level_name(aniketos_boot_level level);

#ifdef __cplusplus
}
#endif
