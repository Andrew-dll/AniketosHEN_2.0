/* Bluetooth audio for AniketosHEN.
 * Ported from HearBridge-PS5 (https://github.com/X-F1REBALL-X/HearBridge-PS5),
 * Copyright (C) 2026 X-F1REBALL-X, licensed under GPL-3.0-or-later. */
#ifndef BT_AUDIO_LINKQ_H
#define BT_AUDIO_LINKQ_H

#define BTA_RSSI_UNKNOWN 127

typedef struct {
    long last_drops;
    long t_last;
    int drops_x10;
} bta_linkq;

void bta_linkq_init(bta_linkq *q);
int  bta_linkq_drops_per_min(bta_linkq *q, long dropped, long now_ms);
int  bta_linkq_rssi_score(int rssi);
int  bta_linkq_score(int rssi, int lq, int drops_per_min, int backlog, int cap);
int  bta_linkq_bars(int score);

#endif
