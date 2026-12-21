/* Copyright (C) 2025 OnionHEN / LightningMods */

#pragma once

#include <aniketos/system_tmp.h>

#include <stdbool.h>
#include <stddef.h>
#include <sys/types.h>

#ifdef __cplusplus
extern "C" {
#endif

#define ANIKETOS_READY_ROOT ANIKETOS_SYSTEM_TMP_READY_ROOT

#define ANIKETOS_READY_UTIL "util"
#define ANIKETOS_READY_KSTUFF "kstuff"
#define ANIKETOS_READY_DAEMON "daemon"
#define ANIKETOS_READY_TOOLBOX "toolbox"
#define ANIKETOS_READY_TOOLBOX_LOADING "toolbox_loading"
#define ANIKETOS_READY_TOOLBOX_CLAIM_FMT "toolbox_claim_%d"

int aniketos_ready_clear_stale_claims(pid_t keep);

#define ANIKETOS_FLAG_FPS_OVERLAY "fps_overlay"
#define ANIKETOS_FLAG_UTIL_BOOTED "util_booted"
#define ANIKETOS_FLAG_BOOTSTRAP_DONE "bootstrap_done"

bool aniketos_ready_signal(const char *name);
bool aniketos_ready_clear(const char *name);
bool aniketos_ready_is_set(const char *name);
bool aniketos_ready_claim(const char *name);

bool aniketos_ready_signal_pid(const char *name, pid_t pid);
bool aniketos_ready_read_pid(const char *name, pid_t *pid_out);
bool aniketos_ready_matches_pid(const char *name, pid_t pid);

bool aniketos_ready_wait(const char *name, int timeout_ms, int poll_ms);
bool aniketos_ready_wait_pid(const char *name, pid_t pid, int timeout_ms,
                             int poll_ms);

bool aniketos_ready_path(const char *name, char *buf, size_t buflen);

#ifdef __cplusplus
}
#endif
