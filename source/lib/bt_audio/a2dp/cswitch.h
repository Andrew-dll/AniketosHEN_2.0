/* Bluetooth audio for AniketosHEN.
 * Ported from HearBridge-PS5 (https://github.com/X-F1REBALL-X/HearBridge-PS5),
 * Copyright (C) 2026 X-F1REBALL-X, licensed under GPL-3.0-or-later. */
#ifndef BTA_CSWITCH_H
#define BTA_CSWITCH_H

#define BTA_CS_IDLE        0
#define BTA_CS_INPLACE     1
#define BTA_CS_INPLACE_SBC 2
#define BTA_CS_RECONNECT   3
#define BTA_CS_DONE        4
#define BTA_CS_GIVEUP      5

#define BTA_CS_TRIES       4

typedef struct {
    int step;
    int want;
    int no_xq;
    int attempt;
    long delay_ms;
} bta_cswitch;

void bta_cs_begin(bta_cswitch *c, int want, int no_xq);
int  bta_cs_next(bta_cswitch *c, int ok, int link_up);
long bta_cs_delay(int attempt);

#endif
