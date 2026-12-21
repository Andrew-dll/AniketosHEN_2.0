/* Bluetooth audio for AniketosHEN.
 * Ported from HearBridge-PS5 (https://github.com/X-F1REBALL-X/HearBridge-PS5),
 * Copyright (C) 2026 X-F1REBALL-X, licensed under GPL-3.0-or-later. */
#include "rate.h"

#include <string.h>

#define RATE_DOWN_GAP_MS 300
#define RATE_UP_CALM_MS 4000
#define RATE_UP_GAP_MS 2000
#define RATE_CAP_HOLD_MS 30000
#define RATE_LATE_CALM_MS 200
#define RATE_LATE_MS 600
#define RATE_LATE_BIG_MS 300

int bta_frames_per_packet(int mtu, int frame_len)
{
    int frames;

    if (frame_len <= 0)
        return 1;
    frames = (mtu - BTA_MEDIA_HDR) / frame_len;
    if (frames > 15)
        frames = 15;
    if (frames < 1)
        frames = 1;
    return frames;
}

int bta_media_queue_cap(int pkt_ms, int target_ms)
{
    int packets;

    if (pkt_ms < 1)
        pkt_ms = 1;
    if (target_ms < 0)
        target_ms = 0;
    packets = (target_ms + pkt_ms / 2) / pkt_ms;
    return packets < BTA_QUEUE_MIN_PKTS ? BTA_QUEUE_MIN_PKTS : packets;
}

void bta_rate_init(bta_rate *rate, int lo, int hi, int start, long now_ms)
{
    rate->lo = lo > BTA_RATE_FLOOR ? lo : BTA_RATE_FLOOR;
    rate->hi = hi < BTA_RATE_CEIL ? hi : BTA_RATE_CEIL;
    if (rate->lo > hi)
        rate->lo = hi;
    if (rate->hi < lo)
        rate->hi = lo;
    rate->cur = start < rate->lo ? rate->lo : start > rate->hi ? rate->hi : start;
    rate->t_down = -100000;
    rate->t_up = -100000;
    rate->t_calm = now_ms;
    rate->last_drops = 0;
    rate->downs = 0;
    rate->ups = 0;
    rate->cap = 0;
    rate->t_cap = -100000;
    rate->t_late = -1;
    rate->hold_until = -100000;
}

void bta_rate_set_ceiling(bta_rate *rate, int cfg_hi, int ceiling)
{
    int hi = cfg_hi < ceiling ? cfg_hi : ceiling;

    if (hi < rate->lo)
        hi = rate->lo;
    rate->hi = hi;
    if (rate->cur > hi)
        rate->cur = hi;
}

void bta_rate_not_calm(bta_rate *rate, long now_ms)
{
    rate->t_calm = now_ms;
}

void bta_rate_hold_floor(bta_rate *rate, long now_ms, long until)
{
    rate->hold_until = until;
    if (rate->cur != rate->lo) {
        rate->cur = rate->lo;
        rate->t_down = now_ms;
        rate->downs++;
    }
    rate->t_calm = until;
}

int bta_rate_update(bta_rate *rate, long now_ms, int queue, int qmax, long drops)
{
    int dropped = drops > rate->last_drops;
    int late_packets = queue - BTA_RATE_SLACK;
    int room_packets = qmax - BTA_RATE_SLACK;
    int step = 0;
    long late_ms = 0;

    rate->last_drops = drops;
    if (now_ms < rate->hold_until) {
        rate->cur = rate->lo;
        rate->t_calm = rate->hold_until;
        rate->t_late = -1;
        return rate->cur;
    }
    if (room_packets < 2)
        room_packets = 2;
    if (late_packets > 0) {
        if (rate->t_late < 0)
            rate->t_late = now_ms;
        late_ms = now_ms - rate->t_late;
    } else {
        rate->t_late = -1;
    }
    if (dropped)
        step = -4;
    else if (late_packets > 0 && late_packets * 2 >= room_packets &&
             late_ms >= RATE_LATE_BIG_MS)
        step = -3;
    else if (late_packets > 0 && late_ms >= RATE_LATE_MS)
        step = -1;

    if (step < 0) {
        rate->t_calm = now_ms;
        if (now_ms - rate->t_down >= RATE_DOWN_GAP_MS && rate->cur > rate->lo) {
            if (step <= -3) {
                rate->cap = rate->cur - 1;
                rate->t_cap = now_ms;
            }
            rate->cur += step;
            if (rate->cur < rate->lo)
                rate->cur = rate->lo;
            rate->t_down = now_ms;
            rate->t_late = late_packets > 0 ? now_ms : -1;
            rate->downs++;
        }
        return rate->cur;
    }
    if (late_ms >= RATE_LATE_CALM_MS) {
        rate->t_calm = now_ms;
        return rate->cur;
    }
    if (now_ms - rate->t_calm >= RATE_UP_CALM_MS &&
        now_ms - rate->t_up >= RATE_UP_GAP_MS &&
        now_ms - rate->t_down >= RATE_UP_CALM_MS &&
        rate->cur < rate->hi) {
        int top = rate->hi;

        if (rate->cap && now_ms - rate->t_cap < RATE_CAP_HOLD_MS && rate->cap < top)
            top = rate->cap;
        if (rate->cur < top) {
            rate->cur += rate->cur + 8 <= top ? 2 : 1;
            if (rate->cur > top)
                rate->cur = top;
            rate->t_up = now_ms;
            rate->ups++;
        }
    }
    return rate->cur;
}

int bta_rate_settled(const bta_rate *rate, long now_ms)
{
    if (!rate || rate->t_late >= 0)
        return 0;
    if (now_ms - rate->t_calm < RATE_UP_CALM_MS)
        return 0;
    if (now_ms - rate->t_down < RATE_UP_CALM_MS)
        return 0;
    return 1;
}

int bta_latency_clamp(int ms)
{
    if (ms < BTA_LAT_MIN_MS)
        return BTA_LAT_MIN_MS;
    if (ms > BTA_LAT_MAX_MS)
        return BTA_LAT_MAX_MS;
    return ms;
}

int bta_latency_frames_cap(int target_ms, int rate_hz, int samples_per)
{
    int frames;

    if (target_ms >= BTA_QUEUE_LOW_MS || rate_hz <= 0 || samples_per <= 0)
        return 0;
    frames = (int)((long)target_ms * rate_hz /
                   ((long)BTA_QUEUE_FLOOR_PKTS * samples_per * 1000L));
    return frames < 2 ? 2 : frames;
}

void bta_latency_estimate(bta_latency *latency, int pkt_ms, int queue_x10,
                          int radio_gap_ms, int sink_x10)
{
    latency->capture_ms = BTA_CAPTURE_MS;
    latency->packet_ms = pkt_ms > 0 ? pkt_ms : 0;
    latency->queue_ms = queue_x10 > 0
                            ? (queue_x10 * latency->packet_ms + 5) / 10
                            : 0;
    latency->radio_ms = radio_gap_ms > 0
                            ? (radio_gap_ms > 500 ? 500 : radio_gap_ms)
                            : 0;
    latency->sink_reported = sink_x10 > 0;
    latency->sink_ms = sink_x10 > 0 ? (sink_x10 + 5) / 10 : BTA_SINK_TYPICAL_MS;
    latency->total_ms = latency->capture_ms + latency->packet_ms +
                        latency->queue_ms + latency->radio_ms + latency->sink_ms;
}

void bta_lat_backoff_init(bta_lat_backoff *backoff)
{
    backoff->extra_ms = 0;
    backoff->bad_s = 0;
    backoff->good_s = 0;
}

int bta_lat_effective(const bta_lat_backoff *backoff, int target_ms)
{
    int target = bta_latency_clamp(target_ms);
    int effective;

    if (target >= BTA_QUEUE_LOW_MS)
        return target;
    effective = target + backoff->extra_ms;
    return effective > BTA_QUEUE_LOW_MS ? BTA_QUEUE_LOW_MS : effective;
}

int bta_lat_auto_clamp(int ms)
{
    if (ms <= 0)
        return BTA_QUEUE_LOW_MS;
    if (ms < BTA_LAT_AUTO_MIN_MS)
        return BTA_LAT_AUTO_MIN_MS;
    if (ms > BTA_LAT_AUTO_MAX_MS)
        return BTA_LAT_AUTO_MAX_MS;
    return ms;
}

void bta_lat_auto_init(bta_lat_auto *state, int start_ms)
{
    memset(state, 0, sizeof *state);
    if (start_ms > BTA_LAT_AUTO_TRUST_MS)
        start_ms = 0;
    state->cur_ms = bta_lat_auto_clamp(start_ms);
    state->start_ms = state->cur_ms;
    state->ignore_s = BTA_LAT_AUTO_START_S;
    state->down_s = -1;
}

static int lat_auto_window_sum(const bta_lat_auto *state)
{
    int i;
    int sum = 0;

    for (i = 0; i < BTA_LAT_AUTO_WIN_S; i++)
        sum += state->win[i];
    return sum;
}

static void lat_auto_reset_window(bta_lat_auto *state)
{
    memset(state->win, 0, sizeof state->win);
    state->good_s = 0;
    state->since_s = 0;
    state->ignore_s = BTA_LAT_AUTO_SETTLE_S;
}

int bta_lat_auto_tick(bta_lat_auto *state, int dropped_this_s, int *changed)
{
    int drops = dropped_this_s < 0 ? 0 : dropped_this_s;
    int window_drops;
    int top;

    if (changed)
        *changed = 0;

    if (state->down_s >= 0) {
        int recent_drops = drops + lat_auto_window_sum(state);

        if (++state->down_s > BTA_LAT_AUTO_DOWN_WATCH_S) {
            state->down_s = -1;
        } else if (drops >= BTA_LAT_AUTO_BAD_DROPS ||
                   recent_drops >= BTA_LAT_AUTO_BAD_DROPS) {
            if (state->cur_ms > state->fail_ms)
                state->fail_ms = state->cur_ms;
            state->cur_ms = state->prev_ms > state->cur_ms
                                ? state->prev_ms
                                : state->cur_ms + BTA_LAT_AUTO_DOWN_MS;
            if (state->cur_ms > BTA_LAT_AUTO_MAX_MS)
                state->cur_ms = BTA_LAT_AUTO_MAX_MS;
            if (state->cur_ms > state->floor_ms)
                state->floor_ms = state->cur_ms;
            if (state->start_ms < state->floor_ms)
                state->start_ms = state->floor_ms;
            state->link_bad = 0;
            state->had_drops = 1;
            state->down_s = -1;
            state->safe_ms = 0;
            lat_auto_reset_window(state);
            state->ignore_s = BTA_LAT_AUTO_SETTLE_S + 2;
            state->recover = 1;
            if (changed)
                *changed = 1;
            return state->cur_ms;
        }
    }
    if (state->ignore_s > 0) {
        state->ignore_s--;
        return state->cur_ms;
    }
    state->win[state->wi] = drops;
    state->wi = (state->wi + 1) % BTA_LAT_AUTO_WIN_S;
    state->since_s++;
    if (drops > 0)
        state->had_drops = 1;
    window_drops = lat_auto_window_sum(state);
    if (window_drops >= BTA_LAT_AUTO_LINK_DROPS) {
        state->link_bad = 1;
        state->good_s = 0;
        return state->cur_ms;
    }
    if (window_drops == 0)
        state->link_bad = 0;
    if (drops > 0) {
        state->good_s = 0;
        if (window_drops >= BTA_LAT_AUTO_BAD_DROPS && !state->link_bad &&
            (state->cur_ms <= state->start_ms ||
             state->since_s >= BTA_LAT_AUTO_WIN_S)) {
            if (state->cur_ms > state->fail_ms)
                state->fail_ms = state->cur_ms;
            top = state->start_ms + BTA_LAT_AUTO_MAX_RAISES * BTA_LAT_AUTO_UP_MS;
            if (top > BTA_LAT_AUTO_MAX_MS)
                top = BTA_LAT_AUTO_MAX_MS;
            if (state->cur_ms < top) {
                if (state->safe_ms > state->cur_ms &&
                    state->safe_ms <= state->cur_ms + BTA_LAT_AUTO_UP_MS)
                    state->cur_ms = state->safe_ms;
                else
                    state->cur_ms += BTA_LAT_AUTO_UP_MS;
                if (state->cur_ms > top)
                    state->cur_ms = top;
                state->safe_ms = 0;
                lat_auto_reset_window(state);
                if (changed)
                    *changed = 1;
            }
        }
        return state->cur_ms;
    }
    state->good_s++;
    if (state->cur_ms <= BTA_LAT_AUTO_MIN_MS)
        return state->cur_ms;
    if (state->cur_ms - BTA_LAT_AUTO_DOWN_MS < state->floor_ms)
        return state->cur_ms;
    if (state->cur_ms - BTA_LAT_AUTO_DOWN_MS <= state->fail_ms) {
        if (state->good_s < BTA_LAT_AUTO_REPROBE_S)
            return state->cur_ms;
        state->fail_ms = 0;
        state->safe_ms = state->cur_ms;
    } else if (state->good_s < (state->had_drops ? BTA_LAT_AUTO_GOOD_DROP_S
                                                : BTA_LAT_AUTO_GOOD_S)) {
        return state->cur_ms;
    }
    state->prev_ms = state->cur_ms;
    state->cur_ms -= BTA_LAT_AUTO_DOWN_MS;
    if (state->cur_ms < BTA_LAT_AUTO_MIN_MS)
        state->cur_ms = BTA_LAT_AUTO_MIN_MS;
    if (state->cur_ms < state->start_ms)
        state->start_ms = state->cur_ms;
    lat_auto_reset_window(state);
    state->down_s = 0;
    if (changed)
        *changed = -1;
    return state->cur_ms;
}

int bta_lat_backoff_tick(bta_lat_backoff *backoff, int target_ms, int drops_per_min)
{
    int target = bta_latency_clamp(target_ms);

    if (target >= BTA_QUEUE_LOW_MS) {
        bta_lat_backoff_init(backoff);
        return target;
    }
    if (drops_per_min >= BTA_LAT_BAD_DPM) {
        backoff->good_s = 0;
        if (++backoff->bad_s >= BTA_LAT_BAD_S &&
            target + backoff->extra_ms < BTA_QUEUE_LOW_MS) {
            backoff->extra_ms += BTA_LAT_STEP_MS;
            backoff->bad_s = 0;
        }
    } else if (drops_per_min == 0) {
        backoff->bad_s = 0;
        if (++backoff->good_s >= BTA_LAT_GOOD_S && backoff->extra_ms > 0) {
            backoff->extra_ms -= BTA_LAT_STEP_MS;
            if (backoff->extra_ms < 0)
                backoff->extra_ms = 0;
            backoff->good_s = 0;
        }
    } else {
        backoff->bad_s = 0;
    }
    if (target + backoff->extra_ms > BTA_QUEUE_LOW_MS)
        backoff->extra_ms = BTA_QUEUE_LOW_MS - target;
    return bta_lat_effective(backoff, target);
}
