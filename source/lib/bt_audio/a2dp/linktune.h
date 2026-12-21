/* Bluetooth audio for AniketosHEN.
 * Ported from HearBridge-PS5 (https://github.com/X-F1REBALL-X/HearBridge-PS5),
 * Copyright (C) 2026 X-F1REBALL-X, licensed under GPL-3.0-or-later. */
#ifndef BTA_LINKTUNE_H
#define BTA_LINKTUNE_H

#define BTA_TUNE_FREEZE_MS  5000
#define BTA_TUNE_RECOVER_MS 10000
#define BTA_TUNE_MIN_PP     5

typedef struct {
    int max_pp;
    int jitter_s;
    long t_drop;
    long t_change;
    long freeze_until;
} bta_tune;

typedef struct {
    long now;
    int per_pkt;
    int fit_pp;
    double cred_pps;
    double need_pps;
    int new_drops;
    int backlog;
    int cap;
} bta_tune_in;

enum { BTA_TUNE_KEEP = 0, BTA_TUNE_SHRINK, BTA_TUNE_GROW, BTA_TUNE_RECOVER, BTA_TUNE_DIP };

void bta_tune_init(bta_tune *t);
int bta_tune_step(bta_tune *t, const bta_tune_in *in);
int bta_tune_frozen(const bta_tune *t, long now);
const char *bta_tune_name(int action);

#endif
