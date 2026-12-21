/* Bluetooth audio for AniketosHEN.
 * Ported from HearBridge-PS5 (https://github.com/X-F1REBALL-X/HearBridge-PS5),
 * Copyright (C) 2026 X-F1REBALL-X, licensed under GPL-3.0-or-later. */
#ifndef BT_AUDIO_CTL_H
#define BT_AUDIO_CTL_H

#include <pthread.h>

#define BTA_GAIN_DEFAULT_PCT 250
#define BTA_GAIN_MAX_PCT     500
#define BTA_BT_NODES_MAX     8
#define BTA_BT_ADAPTER_LABEL 24
#define BTA_EVENT_N          14
#define BTA_EVENT_LEN        80

typedef struct {
    pthread_mutex_t mu;
    int gain_pct;
    int gain_dirty;
    int muted;
    int tone;
    int req_hs_volume;
    int req_connect, req_disconnect, req_stop, req_reset;
    int paused;
    int latency_ms;
    int codec_pref;
    int prefs_dirty;
    int codec_avail;
    int eq_on;
    int eq_db[5];
    unsigned eq_seq;
    int night;
    int night_db10;
    int batt_alert;
    unsigned batt_alert_seq;
    int rest_watch;
    char state[32];
    char device[64];
    char detail[96];
    char why[16];
    char devices_path[96];
    int lat_total, lat_capture, lat_packet, lat_queue, lat_radio, lat_sink;
    int lat_sink_reported;
    char select_path[96];
    char saved_path[96];
    int hs_volume;
    int avrcp;
    long pkts, frames, empty_reads, uptime_s;
    int peak_milli;
    int out_peak_milli;
    char codec[24];
    int sample_rate, bitpool, backlog;
    int per_packet;
    int bitpool_lo, bitpool_hi;
    long dropped;
    int xq_low;
    int chip_vid, chip_pid;
    int bt_external;
    char bt_node[20];
    char bt_pref[20];
    int bt_nodes_n;
    char bt_nodes[BTA_BT_NODES_MAX][20];
    int bt_adapters_n;
    struct {
        char node[20];
        char label[BTA_BT_ADAPTER_LABEL];
        int vid, pid;
        int internal;
    } bt_adapters[BTA_BT_NODES_MAX];
    int req_adapter;
    char events[BTA_EVENT_N][BTA_EVENT_LEN];
    int event_n;
    unsigned cmd_seq;
    int battery;
    long page_seen_ms;
    unsigned long status_polls;
    int batt_pct;
    int batt_src;
    int batt_none;
    int hs_moves;
    int key_vol;
    int key_vol_dirty;
    int link_rssi, link_lq;
    int link_score;
    int drops_min;
    int lat_backoff_ms;
    int latency_auto;
    int lat_auto_ms;
    int lat_normal_ms;
    long t0_s;
} bta_ctl_t;

extern bta_ctl_t bta_shared;

void ctl_init(bta_ctl_t *c);
void ctl_clear_link(bta_ctl_t *c, int drop_device);
void ctl_event(bta_ctl_t *c, const char *line);
void ctl_event_locked(bta_ctl_t *c, const char *line);
long ctl_uptime_s(const bta_ctl_t *c);

#define CTL_LOCK(c)   pthread_mutex_lock(&(c)->mu)
#define CTL_UNLOCK(c) pthread_mutex_unlock(&(c)->mu)

int ctl_effective_gain_milli(int gain_pct, int muted, int hs_volume);

#endif
