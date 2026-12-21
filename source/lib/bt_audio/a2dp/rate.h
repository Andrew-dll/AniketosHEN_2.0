/* Bluetooth audio for AniketosHEN.
 * Ported from HearBridge-PS5 (https://github.com/X-F1REBALL-X/HearBridge-PS5),
 * Copyright (C) 2026 X-F1REBALL-X, licensed under GPL-3.0-or-later. */
#ifndef BTA_RATE_H
#define BTA_RATE_H

#define BTA_RATE_FLOOR 22
#define BTA_RATE_CEIL 53
#define BTA_RATE_SLACK 4

typedef struct {
    int lo;
    int hi;
    int cur;
    long t_down;
    long t_up;
    long t_calm;
    long last_drops;
    int downs;
    int ups;
    int cap;
    long t_cap;
    long t_late;
    long hold_until;
} bta_rate;

void bta_rate_init(bta_rate *rate, int lo, int hi, int start, long now_ms);
void bta_rate_set_ceiling(bta_rate *rate, int cfg_hi, int ceiling);
int bta_rate_update(bta_rate *rate, long now_ms, int queue, int qmax, long drops);
int bta_rate_settled(const bta_rate *rate, long now_ms);
void bta_rate_not_calm(bta_rate *rate, long now_ms);
void bta_rate_hold_floor(bta_rate *rate, long now_ms, long until);

#define BTA_MEDIA_HDR 13
int bta_frames_per_packet(int mtu, int frame_len);

#define BTA_QUEUE_LOW_MS 200
#define BTA_QUEUE_STABLE_MS 1000
#define BTA_QUEUE_MIN_PKTS 4
int bta_media_queue_cap(int pkt_ms, int target_ms);

#define BTA_LAT_MIN_MS 40
#define BTA_LAT_MAX_MS 400
#define BTA_QUEUE_FLOOR_PKTS 8
int bta_latency_clamp(int ms);
int bta_latency_frames_cap(int target_ms, int rate_hz, int samples_per);

#define BTA_CAPTURE_MS 21
#define BTA_SINK_TYPICAL_MS 150
typedef struct {
    int total_ms;
    int capture_ms;
    int packet_ms;
    int queue_ms;
    int radio_ms;
    int sink_ms;
    int sink_reported;
} bta_latency;
void bta_latency_estimate(bta_latency *latency, int pkt_ms, int queue_x10,
                          int radio_gap_ms, int sink_x10);

#define BTA_LAT_STEP_MS 30
#define BTA_LAT_BAD_DPM 6
#define BTA_LAT_BAD_S 5
#define BTA_LAT_GOOD_S 60
typedef struct {
    int extra_ms;
    int bad_s;
    int good_s;
} bta_lat_backoff;
void bta_lat_backoff_init(bta_lat_backoff *backoff);
int bta_lat_backoff_tick(bta_lat_backoff *backoff, int target_ms, int drops_per_min);
int bta_lat_effective(const bta_lat_backoff *backoff, int target_ms);

#define BTA_LAT_AUTO_MIN_MS 60
#define BTA_LAT_AUTO_MAX_MS 260
#define BTA_LAT_AUTO_TRUST_MS 250
#define BTA_LAT_AUTO_UP_MS 40
#define BTA_LAT_AUTO_MAX_RAISES 2
#define BTA_LAT_AUTO_DOWN_MS 10
#define BTA_LAT_AUTO_WIN_S 10
#define BTA_LAT_AUTO_BAD_DROPS 3
#define BTA_LAT_AUTO_LINK_DROPS 15
#define BTA_LAT_AUTO_GOOD_S 45
#define BTA_LAT_AUTO_GOOD_DROP_S 90
#define BTA_LAT_AUTO_DOWN_WATCH_S 20
#define BTA_LAT_AUTO_REPROBE_S 1800
#define BTA_LAT_AUTO_SETTLE_S 3
#define BTA_LAT_AUTO_START_S 10
typedef struct {
    int cur_ms;
    int start_ms;
    int fail_ms;
    int win[BTA_LAT_AUTO_WIN_S];
    int wi;
    int good_s;
    int ignore_s;
    int safe_ms;
    int link_bad;
    int since_s;
    int prev_ms;
    int down_s;
    int floor_ms;
    int had_drops;
    int recover;
} bta_lat_auto;
void bta_lat_auto_init(bta_lat_auto *state, int start_ms);
int bta_lat_auto_tick(bta_lat_auto *state, int dropped_this_s, int *changed);
int bta_lat_auto_clamp(int ms);

#endif
