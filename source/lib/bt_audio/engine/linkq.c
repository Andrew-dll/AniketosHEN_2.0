/* Bluetooth audio for AniketosHEN.
 * Ported from HearBridge-PS5 (https://github.com/X-F1REBALL-X/HearBridge-PS5),
 * Copyright (C) 2026 X-F1REBALL-X, licensed under GPL-3.0-or-later. */
#include "linkq.h"

static int clampi(int value, int lo, int hi)
{
    if (value < lo) return lo;
    if (value > hi) return hi;
    return value;
}

void bta_linkq_init(bta_linkq *q)
{
    q->last_drops = 0;
    q->t_last = 0;
    q->drops_x10 = 0;
}

int bta_linkq_drops_per_min(bta_linkq *q, long dropped, long now_ms)
{
    long dt;
    long delta;
    long long inst;

    if (!q->t_last || dropped < q->last_drops) {
        q->t_last = now_ms;
        q->last_drops = dropped;
        q->drops_x10 = 0;
        return 0;
    }
    dt = now_ms - q->t_last;
    if (dt < 200) return q->drops_x10 / 10;
    delta = dropped - q->last_drops;
    if (delta > dt / 6) {
        inst = 99990;
    } else {
        inst = (long long)delta * 600000LL / dt;
        if (inst > 99990) inst = 99990;
    }
    q->drops_x10 = inst > q->drops_x10 ? (int)inst : q->drops_x10 + ((int)inst - q->drops_x10) / 10;
    q->t_last = now_ms;
    q->last_drops = dropped;
    return q->drops_x10 / 10;
}

int bta_linkq_rssi_score(int rssi)
{
    if (rssi == BTA_RSSI_UNKNOWN || rssi > 20) return -1;
    if (rssi < -90) return 0;
    if (rssi < -20) return clampi((rssi + 90) * 100 / 40, 0, 100);
    if (rssi >= 0) return 100;
    return clampi(100 + rssi * 4, 0, 100);
}

int bta_linkq_score(int rssi, int lq, int drops_per_min, int backlog, int cap)
{
    int rssi_score = bta_linkq_rssi_score(rssi);
    int lq_score = lq > 0 ? (int)((long long)lq * 100 / 255) : -1;
    int radio = -1;
    int penalty = 0;

    if (rssi_score >= 0 && lq_score >= 0) {
        radio = (rssi_score + lq_score) / 2;
    } else if (rssi_score >= 0) {
        radio = rssi_score;
    } else if (lq_score >= 0) {
        radio = lq_score;
    }

    if (drops_per_min > 0) {
        penalty += drops_per_min >= 30 ? 60 : 10 + drops_per_min * 50 / 30;
    }
    if (cap > 0 && backlog > 0) {
        long long scaled = (long long)backlog * 30 / cap;
        penalty += scaled > 30 ? 30 : (int)scaled;
    }

    if (radio < 0) {
        if (drops_per_min < 0) return -1;
        radio = 100;
    }
    return clampi(radio - penalty, 0, 100);
}

int bta_linkq_bars(int score)
{
    if (score < 0) return 0;
    if (score >= 80) return 4;
    if (score >= 55) return 3;
    if (score >= 30) return 2;
    return 1;
}
