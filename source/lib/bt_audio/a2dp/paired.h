/* Bluetooth audio for AniketosHEN.
 * Ported from HearBridge-PS5 (https://github.com/X-F1REBALL-X/HearBridge-PS5),
 * Copyright (C) 2026 X-F1REBALL-X, licensed under GPL-3.0-or-later. */
#ifndef BTA_PAIRED_H
#define BTA_PAIRED_H

#include <stddef.h>
#include "headset_ini.h"

#define PAIRED_MAX 8

int paired_load(const char *path, headset_ini *list, int max);
int paired_save(const char *path, const headset_ini *list, int n);
void paired_put(headset_ini *list, int *n, int max, const headset_ini *d);
int paired_drop(headset_ini *list, int *n, const unsigned char addr[6]);
int paired_find(const headset_ini *list, int n, const unsigned char addr[6]);
int paired_json(const headset_ini *list, int n, const unsigned char *current,
                char *out, size_t cap);
void paired_addr_text(const unsigned char addr[6], char out[18]);

#endif
