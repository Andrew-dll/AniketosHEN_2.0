/* Bluetooth audio for AniketosHEN.
 * Ported from HearBridge-PS5 (https://github.com/X-F1REBALL-X/HearBridge-PS5),
 * Copyright (C) 2026 X-F1REBALL-X, licensed under GPL-3.0-or-later. */
#ifndef BT_AUDIO_AVDTP_H
#define BT_AUDIO_AVDTP_H

#include "btlink.h"

#include <stdint.h>

#define AVDTP_PSM 0x0019
#define BTA_XQ_MIN_BP 35
#define BTA_XQ_CEIL 38
#define BTA_XQ_LOW_BP 30
#define BTA_HQ_MAX_BP 64

typedef struct {
    uint8_t cfg[4];
    int codec;
    int start_bp;
    int ceil;
    int avail;
    const char *name;
} avdtp_codec_pick;

typedef struct {
    int seid;
    uint8_t sbc_caps[4];
    int have_sbc;
    int bitpool_min;
    int bitpool_max;
    int sample_rate;
    int channels;
    int joint_stereo;
    int delay_report;
} avdtp_sink_info;

typedef struct {
    btlink *link;
    unsigned psm;
    unsigned sig_scid;
    unsigned media_scid;
    unsigned char label;
    int int_seid;
    avdtp_sink_info sink;
    int configured;
    int streaming;
    uint8_t sbc_cfg[4];
    int bitpool;
    int bitpool_lo;
    int bitpool_hi;
    uint16_t rtp_seq;
    uint32_t rtp_ts;
    uint32_t rtp_ssrc;
    int in_cmd;
    int remote_closed;
    void *dump;
    int dump_left;
    int quick;
    int peer_opened;
    int remote_cfg;
    int remote_seid;
    uint8_t remote_sbc[4];
    int remote_open;
    int unsupported_format;
    int want_codec;
    int no_xq;
    int held_codec;
    int held_bp;
    avdtp_codec_pick codec;
    int delay_on;
    int sink_delay_x10;
    long delay_reports;
} avdtp_session;

int avdtp_sbc_pick_mode(unsigned char caps0, int *joint, const char **why);
int avdtp_sbc_pick(const uint8_t caps[4], int want, int no_xq, avdtp_codec_pick *out,
                   const char **why, int held_codec, int held_bp);
int avdtp_setup(avdtp_session *s, btlink *link, unsigned avdtp_psm, int want_codec, int no_xq);
int avdtp_send_media(avdtp_session *s, const unsigned char *sbc_frames, int len,
                     int samples_in_packet, int n_sbc_frames);
void avdtp_teardown(avdtp_session *s);
int avdtp_rebind(avdtp_session *s);
int avdtp_switch_codec(avdtp_session *s, int want_codec, int no_xq);
int avdtp_build_media(avdtp_session *s, const unsigned char *sbc_frames, int len,
                      int samples_in_packet, int n_sbc_frames,
                      unsigned char *pkt, int pkt_max);
int avdtp_dump_open(avdtp_session *s, const char *path, int max_pkts);
void avdtp_dump_packet(avdtp_session *s, const unsigned char *p, int n);
void avdtp_dump_close(avdtp_session *s);

#endif
