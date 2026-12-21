/* Bluetooth audio for AniketosHEN.
 * Ported from HearBridge-PS5 (https://github.com/X-F1REBALL-X/HearBridge-PS5),
 * Copyright (C) 2026 X-F1REBALL-X, licensed under GPL-3.0-or-later. */
#include "rejoin.h"

int bta_re_listen_ms(int pages)
{
    static const int delay_ms[BTA_RE_PAGES] = { 2000, 15000, 45000 };
    if (pages < 0) pages = 0;
    if (pages >= BTA_RE_PAGES) return 0;
    return delay_ms[pages];
}

int bta_re_paging(int pages)
{
    return pages >= 0 && pages < BTA_RE_PAGES;
}

int bta_auto_page_ok(int done)
{
    return done >= 0 && done < BTA_AUTO_PAGES;
}

int bta_auto_gap_ms(int done)
{
    static const int delay_ms[BTA_AUTO_PAGES] = { 12000, 30000, 90000 };
    if (done < 0) done = 0;
    if (done >= BTA_AUTO_PAGES) return 0;
    return delay_ms[done];
}

int bta_resume_gap(long mono_prev, long mono_now, long real_prev, long real_now, long gap_ms)
{
    long mono_delta = mono_now - mono_prev;
    long real_delta = real_now - real_prev;
    if (!mono_prev && !real_prev) return 0;
    if (mono_delta > gap_ms) return 1;
    return real_delta > gap_ms && real_delta - mono_delta > gap_ms;
}

int bta_reopen_delay_ms(int attempt)
{
    static const int delay_ms[4] = { 1500, 2500, 4000, 5000 };
    if (attempt < 0) attempt = 0;
    if (attempt >= 4) return 5000;
    return delay_ms[attempt];
}

void bta_rest_init(bta_rest *r)
{
    r->down = 0;
    r->had_stream = 0;
    r->quiet_since = 0;
}

int bta_rest_step(bta_rest *r, int going_down, int woke, int streaming, long now_ms)
{
    if (!r->down) {
        if (!going_down) return BTA_REST_NONE;
        r->down = 1;
        r->had_stream = streaming != 0;
        r->quiet_since = 0;
        return r->had_stream ? BTA_REST_STOP : BTA_REST_NONE;
    }
    if (going_down) {
        r->quiet_since = 0;
        if (!woke) return BTA_REST_NONE;
    } else if (!woke) {
        if (!r->quiet_since) r->quiet_since = now_ms ? now_ms : 1;
        if (now_ms - r->quiet_since < BTA_REST_GIVEUP_MS) return BTA_REST_NONE;
    }
    r->down = 0;
    r->quiet_since = 0;
    if (!r->had_stream) return BTA_REST_NONE;
    r->had_stream = 0;
    return BTA_REST_RESUME;
}

int bta_scan_slots_left(long deadline, long now_ms)
{
    long left = deadline - now_ms - 500;
    if (deadline <= 0 || left < 1280) return 0;
    return (int)(left / 1280);
}
