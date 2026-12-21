/* Bluetooth audio for AniketosHEN.
 * Ported from HearBridge-PS5 (https://github.com/X-F1REBALL-X/HearBridge-PS5),
 * Copyright (C) 2026 X-F1REBALL-X, licensed under GPL-3.0-or-later. */
#ifndef BT_AUDIO_BLOCKLIST_H
#define BT_AUDIO_BLOCKLIST_H

#include "bta_paths.h"

#define BTA_BLOCK_MAX  16
#define BTA_BLOCK_PATH BTA_STATE_DIR "/blocked.txt"

int bta_block_load(const char *path);
int bta_block_has(const unsigned char addr[6]);
int bta_block_add(const unsigned char addr[6]);
int bta_block_remove(const unsigned char addr[6]);
int bta_block_parse(const char *s, unsigned char out[6]);
int bta_block_is_controller(unsigned cod, const char *name);
int bta_block_auto(const unsigned char addr[6], unsigned cod, const char *name);
int bta_block_json(char *out, int cap);

#endif
