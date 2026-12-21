/* Bluetooth audio for AniketosHEN.
 * Ported from HearBridge-PS5 (https://github.com/X-F1REBALL-X/HearBridge-PS5),
 * Copyright (C) 2026 X-F1REBALL-X, licensed under GPL-3.0-or-later. */
#include "connreq.h"

#include <string.h>

int bta_cod_is_av(unsigned cod)
{
    unsigned major = (cod >> 8) & 0x1f;
    unsigned minor = (cod >> 2) & 0x3f;

    if (major != 0x04) return 0;
    switch (minor) {
    case 0x01: case 0x02: case 0x05: case 0x06: case 0x07: case 0x0a:
        return 1;
    default:
        return 0;
    }
}

int bta_connreq_decide(const bta_cr_in *in)
{
    if (!in) return BTA_CR_LEAVE;
    if (in->blocked) return BTA_CR_LEAVE;
    if (!in->is_av) return BTA_CR_LEAVE;
    if (in->is_target) return BTA_CR_TAKE;
    if (in->forgotten) return BTA_CR_REJECT_UNKNOWN;
    if (in->saved) {
        if (in->just_dropped) return BTA_CR_ACCEPT_DROP;
        if (in->held) return BTA_CR_REJECT_BUSY;
        if (in->streaming_other) return BTA_CR_SWITCH;
        if (in->busy_other && !in->bg_page) return BTA_CR_REJECT_BUSY;
        return BTA_CR_TAKE;
    }
    return BTA_CR_REJECT_UNKNOWN;
}

const char *bta_connreq_name(int d)
{
    switch (d) {
    case BTA_CR_TAKE:           return "accepting";
    case BTA_CR_SWITCH:         return "switching to it";
    case BTA_CR_REJECT_BUSY:    return "rejecting (busy, 0x0D)";
    case BTA_CR_REJECT_UNKNOWN: return "rejecting (not saved, 0x0F)";
    case BTA_CR_ACCEPT_DROP:    return "accepting, then closing it cleanly (just left)";
    default:                    return "left to the system";
    }
}

void bta_dropped_note(bta_dropped *d, const unsigned char addr[6], long now)
{
    memcpy(d->addr, addr, 6);
    d->t = now;
    d->on = 1;
}

int bta_dropped_recent(const bta_dropped *d, const unsigned char addr[6], long now, long within_ms)
{
    return d->on && !memcmp(d->addr, addr, 6) && now - d->t >= 0 && now - d->t < within_ms;
}

int bta_drop_is_away(int reason)
{
    return reason == 0x13 || reason == 0x15;
}
