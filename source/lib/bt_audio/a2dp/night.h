/* Bluetooth audio for AniketosHEN.
 * Ported from HearBridge-PS5 (https://github.com/X-F1REBALL-X/HearBridge-PS5),
 * Copyright (C) 2026 X-F1REBALL-X, licensed under GPL-3.0-or-later. */
#ifndef BT_AUDIO_NIGHT_H
#define BT_AUDIO_NIGHT_H

#include <stdint.h>

#define BTA_NIGHT_THRESH_DB  (-30.f)
#define BTA_NIGHT_RATIO       4.f
#define BTA_NIGHT_MAKEUP_DB   9.f
#define BTA_NIGHT_FLOOR_DB   (-62.f)
#define BTA_NIGHT_CEIL        0.89f

typedef struct {
    int on;
    float env;
    float gain;
    float a_env, r_env, a_g, r_g;
} bta_night;

void bta_night_init(bta_night *n, int rate);
void bta_night_set(bta_night *n, int on);
float bta_night_curve_db(float level_db);
void bta_night_process(bta_night *n, int16_t *pcm, int frames);
int bta_night_gain_db10(const bta_night *n);

#endif
