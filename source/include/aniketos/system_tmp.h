/* Copyright (C) 2026 OnionHEN / LightningMods */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#if defined(ANIKETOS_HOST_TEST)
#define ANIKETOS_SYSTEM_TMP_ROOT "/tmp/onionhen"
#else
#define ANIKETOS_SYSTEM_TMP_ROOT "/system_tmp/onionhen"
#endif

#define ANIKETOS_SYSTEM_TMP_IPC_ROOT ANIKETOS_SYSTEM_TMP_ROOT "/ipc"
#define ANIKETOS_SYSTEM_TMP_READY_ROOT ANIKETOS_SYSTEM_TMP_ROOT "/ready"
#define ANIKETOS_SYSTEM_TMP_PID_ROOT ANIKETOS_SYSTEM_TMP_ROOT "/pid"

#define ANIKETOS_SYSTEM_TMP_CRIT_SOCKET ANIKETOS_SYSTEM_TMP_IPC_ROOT "/crit_service"
#define ANIKETOS_SYSTEM_TMP_UTIL_SOCKET ANIKETOS_SYSTEM_TMP_IPC_ROOT "/util_service"
#define ANIKETOS_SYSTEM_TMP_PLUGIN_SOCKET ANIKETOS_SYSTEM_TMP_IPC_ROOT "/plugin_service"
#define ANIKETOS_SYSTEM_TMP_SHELLUI_PLUGIN_SOCKET                                  \
  ANIKETOS_SYSTEM_TMP_IPC_ROOT "/shellui_plugin_bridge"

#define ANIKETOS_SYSTEM_TMP_ELFLDR_STATE                                      \
  ANIKETOS_SYSTEM_TMP_PID_ROOT "/onion_elfldr_9020.PID"
#define ANIKETOS_SYSTEM_TMP_ELFLDR_BUSY                                       \
  ANIKETOS_SYSTEM_TMP_PID_ROOT "/onion_elfldr_9020.busy"
#define ANIKETOS_SYSTEM_TMP_APP_LAUNCHED ANIKETOS_SYSTEM_TMP_ROOT "/app_launched"
#define ANIKETOS_SYSTEM_TMP_PATCH_PLUGIN ANIKETOS_SYSTEM_TMP_ROOT "/patch_plugin"
#define ANIKETOS_SYSTEM_TMP_FPS_SAMPLE ANIKETOS_SYSTEM_TMP_ROOT "/fps_sample"

static inline bool aniketos_system_tmp_pid_path(char *out, size_t out_sz,
                                             const char *key) {
  if (!out || out_sz == 0) {
    return false;
  }
  out[0] = '\0';
  if (!key || !key[0] || strchr(key, '/') || strchr(key, '\\')) {
    return false;
  }
  int written = snprintf(out, out_sz, "%s/%s.PID", ANIKETOS_SYSTEM_TMP_PID_ROOT,
                         key);
  if (written <= 0 || (size_t)written >= out_sz) {
    out[0] = '\0';
    return false;
  }
  return true;
}
