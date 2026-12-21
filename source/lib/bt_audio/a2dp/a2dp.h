/* Bluetooth audio for AniketosHEN.
 * Ported from HearBridge-PS5 (https://github.com/X-F1REBALL-X/HearBridge-PS5),
 * Copyright (C) 2026 X-F1REBALL-X, licensed under GPL-3.0-or-later. */
#ifndef BT_AUDIO_A2DP_H
#define BT_AUDIO_A2DP_H

#include "hci.h"

#include <stdint.h>

typedef struct a2dp_session a2dp_session;

typedef struct {
    unsigned char prefer_addr[6];
    int inquiry_seconds;
} a2dp_open_opts;

#define A2DP_INQ_MAX 32
#define A2DP_NAME_MAX 64

typedef struct {
    unsigned char addr[6];
    uint32_t cod;
    int rssi;
    int have_rssi;
    int audio_likely;
    unsigned char psrm;
    unsigned clock_offset;
    char name[A2DP_NAME_MAX];
} a2dp_inq_dev;

typedef struct {
    unsigned char addr[6];
    char name[A2DP_NAME_MAX];
    uint32_t cod;
    int handle;
    int paired;
    int encrypted;
    unsigned char link_key[16];
    unsigned char key_type;
    int need_pair_mode;
} a2dp_pair_result;

a2dp_session *a2dp_open(hci_t hci, const a2dp_open_opts *opts);
void a2dp_close(a2dp_session *s);
int a2dp_controller_ok(const a2dp_session *s);
int a2dp_local_addr(const a2dp_session *s, unsigned char out[6]);

extern int (*a2dp_inquiry_abort)(void);
extern void (*a2dp_inquiry_progress)(const a2dp_inq_dev *devs, int n);
int a2dp_inquiry(a2dp_session *s, a2dp_inq_dev *out, int max, int *nfound);

void a2dp_rank_log_reset(void);
int a2dp_rank_sinks(const a2dp_inq_dev *found, int n,
                    const unsigned char prefer_addr[6], int *order, int max);
int a2dp_pick_sink(const a2dp_inq_dev *found, int n,
                   const unsigned char prefer_addr[6]);

int a2dp_pair(a2dp_session *s, const a2dp_inq_dev *target, a2dp_pair_result *out);
extern int a2dp_pair_keep_acl;
extern long a2dp_scan_deadline_ms;
extern int a2dp_scan_evmask_sent;

#endif
