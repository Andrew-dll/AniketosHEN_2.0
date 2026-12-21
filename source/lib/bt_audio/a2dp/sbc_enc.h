/* Bluetooth audio for AniketosHEN.
 * Ported from HearBridge-PS5 (https://github.com/X-F1REBALL-X/HearBridge-PS5),
 * Copyright (C) 2026 X-F1REBALL-X, licensed under GPL-3.0-or-later.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef BT_AUDIO_SBC_ENC_H
#define BT_AUDIO_SBC_ENC_H

#include <stddef.h>
#include <stdint.h>

enum { BTA_SBC_FS_16K = 0, BTA_SBC_FS_32K = 1, BTA_SBC_FS_44K1 = 2, BTA_SBC_FS_48K = 3 };
enum { BTA_SBC_MONO = 0, BTA_SBC_DUAL = 1, BTA_SBC_STEREO = 2, BTA_SBC_JOINT = 3 };
enum { BTA_SBC_LOUDNESS = 0, BTA_SBC_SNR = 1 };

typedef struct {
    int fs_code;
    int mode;
    int alloc;
    int nblocks;
    int nsub;
    int bitpool;
    double hist[2][80];
} bta_sbc_state;

int    bta_sbc_setup(bta_sbc_state *st);
int    bta_sbc_channels(const bta_sbc_state *st);
size_t bta_sbc_frame_len(const bta_sbc_state *st);
size_t bta_sbc_pcm_bytes(const bta_sbc_state *st);

int bta_sbc_encode_frame(bta_sbc_state *st, const int16_t *pcm,
                         uint8_t *out, size_t out_max);

uint8_t bta_sbc_crc8(const uint8_t *buf, size_t nbits);

#endif
