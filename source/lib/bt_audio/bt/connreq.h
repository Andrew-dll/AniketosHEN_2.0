/* Bluetooth audio for AniketosHEN.
 * Ported from HearBridge-PS5 (https://github.com/X-F1REBALL-X/HearBridge-PS5),
 * Copyright (C) 2026 X-F1REBALL-X, licensed under GPL-3.0-or-later. */
#ifndef BT_AUDIO_CONNREQ_H
#define BT_AUDIO_CONNREQ_H

typedef struct {
    int is_av;
    int saved;
    int forgotten;
    int held;
    int is_target;
    int streaming_other;
    int busy_other;
    int bg_page;
    int blocked;
    int just_dropped;
} bta_cr_in;

enum {
    BTA_CR_LEAVE = 0,
    BTA_CR_TAKE,
    BTA_CR_SWITCH,
    BTA_CR_REJECT_BUSY,
    BTA_CR_REJECT_UNKNOWN,
    BTA_CR_ACCEPT_DROP
};

#define BTA_DROPPED_MS      10000
#define BTA_DROPPED_PAGE_MS 60000

typedef struct {
    unsigned char addr[6];
    long t;
    int on;
} bta_dropped;

void bta_dropped_note(bta_dropped *d, const unsigned char addr[6], long now);
int bta_dropped_recent(const bta_dropped *d, const unsigned char addr[6], long now, long within_ms);

int bta_drop_is_away(int reason);
int bta_cod_is_av(unsigned cod);
int bta_connreq_decide(const bta_cr_in *in);
const char *bta_connreq_name(int d);

#endif
