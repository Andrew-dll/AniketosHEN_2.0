/* Bluetooth audio for AniketosHEN.
 * Ported from HearBridge-PS5 (https://github.com/X-F1REBALL-X/HearBridge-PS5),
 * Copyright (C) 2026 X-F1REBALL-X, licensed under GPL-3.0-or-later. */
#include "sdp_a2dp.h"
#include "util.h"

#include <string.h>

int sdp_one_round;

static int s_sdp_no_sink;
static int s_sdp_fallback;

static int pump_for(btlink *link, int duration_ms)
{
    long deadline = now_ms() + duration_ms;

    while (now_ms() < deadline) {
        if (btlink_pump(link, 40) < 0) return 0;
    }
    return 1;
}

static int find_l2cap_psm(const unsigned char *p, int n, unsigned *out_psm)
{
    int i = 0;
    int after_l2cap = 0;

    while (i < n) {
        int type = p[i] >> 3;
        int size = p[i] & 7;
        int hdr_len;
        int value_len;

        if (type == 0) {
            i++;
            after_l2cap = 0;
            continue;
        }
        if (size < 5) {
            static const int fixed[5] = { 1, 2, 4, 8, 16 };
            value_len = fixed[size];
            hdr_len = 1;
        } else if (size == 5) {
            if (i + 1 >= n) return 0;
            value_len = p[i + 1];
            hdr_len = 2;
        } else if (size == 6) {
            if (i + 2 >= n) return 0;
            value_len = (int)be16(p + i + 1);
            hdr_len = 3;
        } else {
            unsigned len32;
            if (i + 4 >= n) return 0;
            len32 = be32(p + i + 1);
            if (len32 > (unsigned)(n - i - 5)) return 0;
            value_len = (int)len32;
            hdr_len = 5;
        }
        if (value_len > n - i - hdr_len) return 0;

        if (type == 6 || type == 7) {
            if (find_l2cap_psm(p + i + hdr_len, value_len, out_psm)) return 1;
            after_l2cap = 0;
        } else if (type == 3 && value_len == 2) {
            after_l2cap = (be16(p + i + hdr_len) == 0x0100);
        } else if (type == 1 && value_len == 2 && after_l2cap) {
            *out_psm = be16(p + i + hdr_len);
            return 1;
        } else {
            after_l2cap = 0;
        }
        i += hdr_len + value_len;
    }
    return 0;
}

static unsigned open_fresh_sdp(btlink *link)
{
    unsigned scid;
    int attempt;

    btlink_chan_close_psm(link, BTLINK_PSM_SDP);
    if (!pump_for(link, 300)) return 0;

    for (attempt = 0; attempt < 2; attempt++) {
        if (!btlink_is_up(link)) return 0;
        if (attempt) {
            btlink_chan_close_psm(link, BTLINK_PSM_SDP);
            if (!pump_for(link, 400)) return 0;
        }
        scid = btlink_chan_open(link, BTLINK_PSM_SDP, 10000);
        if (scid) return scid;
    }
    return 0;
}

static unsigned search_once(btlink *link, unsigned scid, int timeout_ms)
{
    static const unsigned char search_body[] = {
        0x35, 0x03, 0x19, 0x11, 0x0B,
        0xFF, 0xFF,
        0x35, 0x05, 0x0A, 0x00, 0x04, 0x00, 0x09,
    };
    unsigned char req[64];
    unsigned char rsp[1024];
    unsigned char attr_bytes[2048];
    unsigned char cont[16];
    int attr_len = 0;
    int cont_len = 0;
    unsigned tid = 1;
    long deadline;
    unsigned psm = 0;
    int tries = 0;

    deadline = now_ms() + (timeout_ms > 0 ? timeout_ms : 15000);

    while (now_ms() < deadline && tries < 6) {
        int req_len = 5;
        int got;

        if (!btlink_chan_is_open(link, scid)) return 0;

        memcpy(req + req_len, search_body, sizeof search_body);
        req_len += (int)sizeof search_body;
        req[req_len++] = (unsigned char)cont_len;
        if (cont_len) {
            memcpy(req + req_len, cont, (size_t)cont_len);
            req_len += cont_len;
        }
        tid = (tid + 1) & 0xFFFF;
        if (!tid) tid = 1;
        req[0] = 0x06;
        req[1] = (unsigned char)(tid >> 8);
        req[2] = (unsigned char)tid;
        req[3] = (unsigned char)((req_len - 5) >> 8);
        req[4] = (unsigned char)(req_len - 5);

        if (!btlink_l2_send(link, scid, req, req_len)) return 0;
        tries++;

        got = btlink_wait_rx(link, scid, rsp, (int)sizeof rsp, 5000);
        if (got < 5) continue;
        if (be16(rsp + 1) != tid) continue;
        if (rsp[0] != 0x07 || got < 8) return 0;
        {
            int bytes = (int)be16(rsp + 5);
            int cont_byte;
            if (8 + bytes > got) return 0;
            if (attr_len + bytes > (int)sizeof attr_bytes) return 0;
            memcpy(attr_bytes + attr_len, rsp + 7, (size_t)bytes);
            attr_len += bytes;
            cont_byte = rsp[7 + bytes];
            if (cont_byte > 0) {
                if (cont_byte > (int)sizeof cont ||
                    8 + bytes + cont_byte > got) return 0;
                memcpy(cont, rsp + 8 + bytes, (size_t)cont_byte);
                cont_len = cont_byte;
                tries = 0;
                continue;
            }
            cont_len = 0;
        }
        if (attr_len <= 2) {
            s_sdp_no_sink = 1;
            return 0;
        }
        if (find_l2cap_psm(attr_bytes, attr_len, &psm) && psm) return psm;
        return BTLINK_PSM_AVDTP;
    }
    return 0;
}

unsigned sdp_find_avdtp_psm(btlink *link, int timeout_ms)
{
    unsigned psm = 0;
    int per_round;
    int round;

    if (!link || !btlink_is_up(link)) return 0;

    per_round = timeout_ms > 0 ? timeout_ms / 2 : 12000;
    if (per_round < 8000) per_round = 8000;
    if (sdp_one_round && timeout_ms > 0) per_round = timeout_ms;

    s_sdp_no_sink = 0;
    s_sdp_fallback = 0;

    for (round = 0; round < (sdp_one_round ? 1 : 2) && !psm &&
                    !s_sdp_no_sink && btlink_is_up(link); round++) {
        unsigned scid = open_fresh_sdp(link);
        if (!scid) continue;
        psm = search_once(link, scid, per_round);
        btlink_chan_close(link, scid);
        if (!psm) (void)pump_for(link, 400);
    }

    if (!psm) {
        if (s_sdp_no_sink || !btlink_is_up(link)) return 0;
        s_sdp_fallback = 1;
        return BTLINK_PSM_AVDTP;
    }
    return psm;
}

int sdp_probe_a2dp_sink(btlink *link, int timeout_ms, unsigned *psm)
{
    unsigned p = sdp_find_avdtp_psm(link, timeout_ms);

    if (psm) *psm = sdp_avdtp_psm_or_default(p);
    if (s_sdp_no_sink) return 0;
    if (!p || s_sdp_fallback) return -1;
    return 1;
}
