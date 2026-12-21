/* Bluetooth audio for AniketosHEN.
 * Ported from HearBridge-PS5 (https://github.com/X-F1REBALL-X/HearBridge-PS5),
 * Copyright (C) 2026 X-F1REBALL-X, licensed under GPL-3.0-or-later. */
#ifndef BT_AUDIO_CREDS_H
#define BT_AUDIO_CREDS_H

#include <stdint.h>

typedef struct {
    uint64_t authid;
    uint8_t  caps[16];
    int      have_caps;
    int      saved;
} bta_creds;

uint64_t creds_elevate(uint64_t authid, bta_creds *saved, const char *tag);
void creds_restore(bta_creds *saved, const char *tag);

#endif
