/* Bluetooth audio for AniketosHEN.
 * Ported from HearBridge-PS5 (https://github.com/X-F1REBALL-X/HearBridge-PS5),
 * Copyright (C) 2026 X-F1REBALL-X, licensed under GPL-3.0-or-later. */
#ifndef BT_AUDIO_TXPATH_H
#define BT_AUDIO_TXPATH_H

#define BTA_SPARE_PROVE_MS 1000

int bta_acl_frame_handle(const unsigned char *f, int n);
int bta_evt_disc_handle(const unsigned char *ev, int n);
int bta_evt_is_nocp(const unsigned char *ev, int n);

typedef struct {
    int           on_spare;
    int           spare_bad;
    long          t_switch;
    unsigned long sent_spare;
    unsigned long nocp_spare;
} bta_txpath;

void bta_txpath_init(bta_txpath *t);
int  bta_txpath_stall(bta_txpath *t, int spare_open, long now);
void bta_txpath_sent(bta_txpath *t);
void bta_txpath_nocp(bta_txpath *t);
int  bta_txpath_check(bta_txpath *t, long now);
int  bta_txpath_disc(bta_txpath *t);

#endif
