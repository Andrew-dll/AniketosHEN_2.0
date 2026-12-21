/* Bluetooth audio for AniketosHEN.
 * Ported from HearBridge-PS5 (https://github.com/X-F1REBALL-X/HearBridge-PS5),
 * Copyright (C) 2026 X-F1REBALL-X, licensed under GPL-3.0-or-later. */
#ifndef BT_AUDIO_SBC_H
#define BT_AUDIO_SBC_H

#include <stddef.h>
#include <stdint.h>

typedef struct {
    int sample_rate;
    int channels;
    int bitpool;
    int blocks;
    int subbands;
    int allocation;
    int joint_stereo;
    uint8_t a2dp_ie[4];
    int have_a2dp_ie;
} sbc_config;

typedef struct sbc_encoder sbc_encoder;

sbc_encoder *sbc_encoder_open(const sbc_config *cfg);
void         sbc_encoder_close(sbc_encoder *e);

int sbc_encoder_encode(sbc_encoder *e, const int16_t *pcm, int frames,
                       unsigned char *out, size_t out_max);

size_t sbc_encoder_frame_bytes(const sbc_encoder *e);
int    sbc_encoder_set_bitpool(sbc_encoder *e, int bitpool);
int    sbc_encoder_bitpool(const sbc_encoder *e);
size_t sbc_encoder_codesize(const sbc_encoder *e);
int    sbc_encoder_frame_samples(const sbc_encoder *e);

#endif
