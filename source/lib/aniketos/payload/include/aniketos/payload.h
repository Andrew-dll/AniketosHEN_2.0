/* Copyright (C) 2025 OnionHEN / LightningMods */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>

#include <aniketos/payload_identity.h>

#ifdef __cplusplus
extern "C" {
#endif

bool aniketos_payload_is_elf(const void *buf, size_t size);
bool aniketos_payload_elf_key_from_name(const char *name, char *out,
                                       size_t out_sz);

void aniketos_payload_pid_path(char *out, size_t out_sz, const char *title_id);
pid_t aniketos_payload_read_pid_file(const char *pid_path);
void aniketos_payload_write_pid_file(const char *pid_path, pid_t pid);

bool aniketos_payload_running(const char *title_id);

pid_t aniketos_payload_launch_elfldr(const char *title_id, const char *path);

uint8_t *aniketos_payload_read_file(const char *path, size_t *out_size);

bool aniketos_payload_load(const char *path, const char *filename);
bool aniketos_payload_load_with_key(const char *path, const char *filename,
                                    const char *key);

#ifdef __cplusplus
}
#endif
