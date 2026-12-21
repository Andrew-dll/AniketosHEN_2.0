/* Bluetooth audio for AniketosHEN.
 * Ported from HearBridge-PS5 (https://github.com/X-F1REBALL-X/HearBridge-PS5),
 * Copyright (C) 2026 X-F1REBALL-X, licensed under GPL-3.0-or-later. */
#ifndef BT_AUDIO_AVCAP2_H
#define BT_AUDIO_AVCAP2_H

#include <stdint.h>

typedef struct avcap2_session avcap2_session;

avcap2_session *avcap2_session_open(void);
void avcap2_session_close(avcap2_session *s);
int avcap2_probe(void);
int avcap2_session_read_s16(avcap2_session *s, int16_t *out, int max_frames,
                            float *peak_abs);

#endif
