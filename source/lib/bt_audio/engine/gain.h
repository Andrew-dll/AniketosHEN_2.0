/* Bluetooth audio for AniketosHEN.
 * Ported from HearBridge-PS5 (https://github.com/X-F1REBALL-X/HearBridge-PS5),
 * Copyright (C) 2026 X-F1REBALL-X, licensed under GPL-3.0-or-later. */
#ifndef BT_AUDIO_GAIN_H
#define BT_AUDIO_GAIN_H

#include <stdint.h>

#define BTA_LIMIT_KNEE 0.80f

int gain_parse_pct(const char *text);
void gain_format(int pct, char *out, int max);
void gain_limiter_reset(void);
int gain_apply_soft(int16_t *pcm, int samples, int gain_milli);

int gain_apply_soft_eq(int16_t *pcm, int samples, int gain_milli, void *eq);

#endif
