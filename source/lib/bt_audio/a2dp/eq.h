/* Bluetooth audio for AniketosHEN.
 * Ported from HearBridge-PS5 (https://github.com/X-F1REBALL-X/HearBridge-PS5),
 * Copyright (C) 2026 X-F1REBALL-X, licensed under GPL-3.0-or-later. */
#ifndef BT_AUDIO_EQ_H
#define BT_AUDIO_EQ_H

#define BTA_EQ_NB 5

typedef struct { float b0, b1, b2, a1, a2; } bta_biquad;

typedef struct bta_eq_s {
    int on;
    int db[BTA_EQ_NB];
    int active[BTA_EQ_NB];
    bta_biquad bq[BTA_EQ_NB];
    float z[BTA_EQ_NB][2][2];
} bta_eq;

extern const int bta_eq_hz[BTA_EQ_NB];

void bta_eq_init(bta_eq *e);
void bta_eq_set(bta_eq *e, int on, const int db[BTA_EQ_NB], int sample_rate);
void bta_eq_process(bta_eq *e, float *lr, int frames);
float bta_eq_response_db(const bta_eq *e, float hz, int sample_rate);

double bta_sin(double x);
double bta_cos(double x);
double bta_pow10(double x);
double bta_sqrt(double x);
double bta_log10(double x);

#endif
