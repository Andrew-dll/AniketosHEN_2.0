/* Copyright (C) 2025 OnionHEN / LightningMods */

#pragma once

#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

bool if_exists(const char *path);

bool touch_file(const char *path);

bool write_file_atomic(const char *path, const void *data, size_t size);

bool write_file_atomic_if_changed(const char *path, const void *data,
                                  size_t size);

bool mkdir_tree(const char *path);

bool rmtree(const char *path);

typedef void (*aniketos_fs_progress_fn)(size_t completed, size_t total,
                                        void *user);

bool rmtree_with_progress(const char *path, aniketos_fs_progress_fn progress,
                          void *user);

#ifdef __cplusplus
}
#endif
