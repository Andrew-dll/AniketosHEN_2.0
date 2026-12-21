/* Copyright (C) 2025 OnionHEN / LightningMods */

#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <sys/types.h>

#ifndef ANIKETOS_PROC_PROCESS_NAME_LEN
#define ANIKETOS_PROC_PROCESS_NAME_LEN 128
#endif

#ifndef ANIKETOS_PROC_KI_COMM_LEN
#define ANIKETOS_PROC_KI_COMM_LEN 19
#endif

#ifndef ANIKETOS_PROC_KI_TDNAM_LEN
#define ANIKETOS_PROC_KI_TDNAM_LEN 16
#endif

#ifdef __cplusplus
extern "C" {
#endif

pid_t aniketos_find_pid(const char *name);
pid_t aniketos_find_pid_substr(const char *substr);
pid_t aniketos_find_pid_ex(const char *name, bool needle, bool for_bigapp);
bool aniketos_proc_is_alive(pid_t pid);

typedef int (*aniketos_get_process_name_fn)(int pid, char *name);
typedef int (*aniketos_get_app_info_fn)(pid_t pid, void *app_info);
typedef int (*aniketos_get_bigapp_id_fn)(void);

typedef struct aniketos_bigapp_process {
  pid_t pid;
  int appid;
  char process_name[ANIKETOS_PROC_PROCESS_NAME_LEN];
  uint64_t session_generation;
} aniketos_bigapp_process_t;

void aniketos_proc_set_sce_hooks(aniketos_get_process_name_fn get_name,
                                 aniketos_get_app_info_fn get_app_info,
                                 aniketos_get_bigapp_id_fn get_bigapp);
int aniketos_resolve_running_bigapp(aniketos_bigapp_process_t *out);
pid_t find_pid(const char *name);

#ifdef __cplusplus
}

inline bool isProcessAlive(int pid) noexcept {
  return aniketos_proc_is_alive(static_cast<pid_t>(pid));
}
#else
static inline bool isProcessAlive(pid_t pid) { return aniketos_proc_is_alive(pid); }
#endif
