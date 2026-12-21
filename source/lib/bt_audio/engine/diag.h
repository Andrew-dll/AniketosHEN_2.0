/* Bluetooth audio for AniketosHEN.
 * Ported from HearBridge-PS5 (https://github.com/X-F1REBALL-X/HearBridge-PS5),
 * Copyright (C) 2026 X-F1REBALL-X, licensed under GPL-3.0-or-later. */
#ifndef BT_AUDIO_DIAG_H
#define BT_AUDIO_DIAG_H

#include <stddef.h>

#define DIAG_MAX_ENTRIES 96
#define DIAG_KEY_MAX     40
#define DIAG_VAL_MAX     480

void diag_init(const char *path);
void diag_set_path(const char *path);
void diag_set(const char *key, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
int diag_text(char *out, size_t cap);
int diag_save(void);

#endif
