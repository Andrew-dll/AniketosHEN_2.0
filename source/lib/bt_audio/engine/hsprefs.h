/* Bluetooth audio for AniketosHEN.
 * Ported from HearBridge-PS5 (https://github.com/X-F1REBALL-X/HearBridge-PS5),
 * Copyright (C) 2026 X-F1REBALL-X, licensed under GPL-3.0-or-later. */
#ifndef BT_AUDIO_HSPREFS_H
#define BT_AUDIO_HSPREFS_H

#include "bta_paths.h"

#define BTA_PREFS_DIR BTA_STATE_DIR "/prefs"

enum { BTA_CODEC_AUTO = 0, BTA_CODEC_SBC = 1, BTA_CODEC_SBC_HQ = 2, BTA_CODEC_SBC_XQ = 3, BTA_CODEC_N };

#define BTA_EQ_BANDS   5
#define BTA_EQ_MAX_DB 12

#define BTA_LAT_MIN_MS      40
#define BTA_LAT_MAX_MS     400
#define BTA_LAT_DEFAULT_MS 200

typedef struct {
    int codec;
    int auto_no_xq;
    int latency_ms;
    int eq_on;
    int eq_db[BTA_EQ_BANDS];
    int gain_pct;
    int gain_user;
    int hs_vol;
    int held_codec;
    int held_bp;
    int night;
    int lat_auto;
    int lat_learned;
} bta_prefs;

#define BTA_PREFS_GAIN_DEFAULT   250
#define BTA_PREFS_HS_VOL_DEFAULT 64

void bta_prefs_default(bta_prefs *p);
int bta_prefs_lat_auto(const bta_prefs *p);
int bta_prefs_gain(const bta_prefs *p);
int bta_prefs_hs_volume(const bta_prefs *p);
void bta_prefs_new_headset(bta_prefs *p);
void bta_prefs_parse(bta_prefs *p, const char *text);
int bta_prefs_format(const bta_prefs *p, char *out, int max);
const char *bta_codec_key(int codec);
int bta_codec_from_key(const char *s);
void bta_prefs_path(const char *dir, const unsigned char addr[6], char *out, int max);
int bta_prefs_load(const char *dir, const unsigned char addr[6], bta_prefs *p);
int bta_prefs_save(const char *dir, const unsigned char addr[6], const bta_prefs *p);

#endif
