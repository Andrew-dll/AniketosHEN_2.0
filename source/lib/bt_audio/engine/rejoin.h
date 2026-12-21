/* Bluetooth audio for AniketosHEN.
 * Ported from HearBridge-PS5 (https://github.com/X-F1REBALL-X/HearBridge-PS5),
 * Copyright (C) 2026 X-F1REBALL-X, licensed under GPL-3.0-or-later. */
#ifndef BT_AUDIO_REJOIN_H
#define BT_AUDIO_REJOIN_H

#define BTA_RE_PAGES 3
#define BTA_WAKE_GAP_MS 30000
#define BTA_AUTO_PAGES 3
#define BTA_RESUME_PAGE_WINDOW_MS 180000
#define BTA_REST_GIVEUP_MS 30000
#define BTA_PAIR_CALLBACK_MS 9000

enum { BTA_REST_NONE = 0, BTA_REST_STOP = 1, BTA_REST_RESUME = 2 };

typedef struct {
    int  down;
    int  had_stream;
    long quiet_since;
} bta_rest;

int bta_auto_page_ok(int done);
int bta_auto_gap_ms(int done);
int bta_re_listen_ms(int pages);
int bta_re_paging(int pages);
int bta_resume_gap(long mono_prev, long mono_now, long real_prev, long real_now, long gap_ms);
int bta_reopen_delay_ms(int attempt);
int bta_scan_slots_left(long deadline, long now);
void bta_rest_init(bta_rest *r);
int  bta_rest_step(bta_rest *r, int going_down, int woke, int streaming, long now_ms);

#endif
