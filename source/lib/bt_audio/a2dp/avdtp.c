/* Bluetooth audio for AniketosHEN.
 * Ported from HearBridge-PS5 (https://github.com/X-F1REBALL-X/HearBridge-PS5),
 * Copyright (C) 2026 X-F1REBALL-X, licensed under GPL-3.0-or-later. */
#include "avdtp.h"
#include "hsprefs.h"
#include "util.h"

#include <string.h>

#define AV_DISCOVER             0x01
#define AV_GET_CAPABILITIES     0x02
#define AV_SET_CONFIGURATION    0x03
#define AV_GET_CONFIGURATION    0x04
#define AV_RECONFIGURE          0x05
#define AV_OPEN                 0x06
#define AV_START                0x07
#define AV_CLOSE                0x08
#define AV_SUSPEND              0x09
#define AV_ABORT                0x0A
#define AV_SECURITY_CONTROL     0x0B
#define AV_GET_ALL_CAPABILITIES 0x0C
#define AV_DELAY_REPORT         0x0D

#define AV_CAT_MEDIA_TRANSPORT 0x01
#define AV_CAT_MEDIA_CODEC     0x07
#define AV_CAT_DELAY_REPORTING 0x08

#define AV_MSG_COMMAND 0
#define AV_MSG_GEN_REJ 1
#define AV_MSG_ACCEPT  2
#define AV_MSG_REJECT  3

#define AV_PKT_SINGLE 0
#define AV_PKT_START  1
#define AV_PKT_CONT   2
#define AV_PKT_END    3

#define AV_HDR(label, pkt, msg) \
    ((unsigned char)((((label) & 0x0F) << 4) | (((pkt) & 0x03) << 2) | ((msg) & 0x03)))

#define AV_RSP_TIMEOUT_MS 5000
#define AV_CMD_TRIES      2
#define AV_ERR_BAD_STATE  0x31

static unsigned char next_label(avdtp_session *s)
{
    s->label = (unsigned char)((s->label + 1) & 0x0F);
    if (!s->label) s->label = 1;
    return s->label;
}

static void avdtp_answer_remote(avdtp_session *s, unsigned scid,
                                const unsigned char *cmd, int len)
{
    unsigned char r[24];
    unsigned char rlabel = (cmd[0] >> 4) & 0x0F;
    unsigned char sig = cmd[1] & 0x3F;
    int n = 2;

    r[1] = sig;
    switch (sig) {
    case AV_DISCOVER:
        r[0] = AV_HDR(rlabel, AV_PKT_SINGLE, AV_MSG_ACCEPT);
        r[n++] = (unsigned char)(((s->int_seid & 0x3F) << 2) |
                                 (s->configured ? 0x02 : 0x00));
        r[n++] = 0x00;
        break;
    case AV_GET_CAPABILITIES:
    case AV_GET_ALL_CAPABILITIES:
        r[0] = AV_HDR(rlabel, AV_PKT_SINGLE, AV_MSG_ACCEPT);
        r[n++] = AV_CAT_MEDIA_TRANSPORT;
        r[n++] = 0x00;
        r[n++] = AV_CAT_MEDIA_CODEC;
        r[n++] = 0x06;
        r[n++] = 0x00;
        r[n++] = 0x00;
        r[n++] = 0x13;
        r[n++] = 0xFF;
        r[n++] = 2;
        r[n++] = 53;
        break;
    case AV_ABORT:
        r[0] = AV_HDR(rlabel, AV_PKT_SINGLE, AV_MSG_ACCEPT);
        if (s->streaming) s->remote_closed = 1;
        break;
    case AV_GET_CONFIGURATION:
        if (!s->configured) goto bad_state;
        r[0] = AV_HDR(rlabel, AV_PKT_SINGLE, AV_MSG_ACCEPT);
        r[n++] = AV_CAT_MEDIA_TRANSPORT;
        r[n++] = 0x00;
        r[n++] = AV_CAT_MEDIA_CODEC;
        r[n++] = 0x06;
        r[n++] = 0x00;
        r[n++] = 0x00;
        memcpy(r + n, s->sbc_cfg, 4);
        n += 4;
        break;
    case AV_START:
    case AV_SUSPEND:
        if (!s->media_scid) goto bad_state;
        r[0] = AV_HDR(rlabel, AV_PKT_SINGLE, AV_MSG_ACCEPT);
        s->streaming = (sig == AV_START);
        break;
    case AV_CLOSE:
        if (!s->configured) goto bad_state;
        r[0] = AV_HDR(rlabel, AV_PKT_SINGLE, AV_MSG_ACCEPT);
        s->remote_closed = 1;
        break;
    case AV_DELAY_REPORT:
        r[0] = AV_HDR(rlabel, AV_PKT_SINGLE, AV_MSG_ACCEPT);
        if (len >= 5) {
            unsigned d = (unsigned)((cmd[3] << 8) | cmd[4]);
            s->sink_delay_x10 = (int)d;
            s->delay_reports++;
        }
        break;
    case AV_SET_CONFIGURATION: {
        int off = 4, ok = 0, dly = 0;
        unsigned char cfg[4] = { 0, 0, 0, 0 };

        if (s->configured || len < 4) goto setcfg_bad;
        while (off + 2 <= len) {
            int cat = cmd[off], cl = cmd[off + 1];
            if (off + 2 + cl > len) break;
            if (cat == AV_CAT_MEDIA_CODEC && cl >= 6 &&
                (cmd[off + 2] >> 4) == 0 && cmd[off + 3] == 0) {
                memcpy(cfg, cmd + off + 4, 4);
                ok = (cfg[0] & 0x10) && (cfg[0] & 0x03) && cfg[3] >= cfg[2] && cfg[3] >= 2;
            }
            if (cat == AV_CAT_DELAY_REPORTING) dly = 1;
            off += 2 + cl;
        }
        if (!ok) {
            r[0] = AV_HDR(rlabel, AV_PKT_SINGLE, AV_MSG_REJECT);
            r[n++] = AV_CAT_MEDIA_CODEC;
            r[n++] = 0x29;
            break;
        }
        s->remote_cfg = 1;
        s->remote_seid = cmd[3] >> 2;
        memcpy(s->remote_sbc, cfg, 4);
        s->delay_on = dly;
        r[0] = AV_HDR(rlabel, AV_PKT_SINGLE, AV_MSG_ACCEPT);
        break;
    setcfg_bad:
        r[0] = AV_HDR(rlabel, AV_PKT_SINGLE, AV_MSG_REJECT);
        r[n++] = 0x00;
        r[n++] = AV_ERR_BAD_STATE;
        break;
    }
    case AV_OPEN:
        if (s->remote_cfg && !s->remote_open) {
            s->remote_open = 1;
            r[0] = AV_HDR(rlabel, AV_PKT_SINGLE, AV_MSG_ACCEPT);
            break;
        }
        goto bad_state;
    case AV_RECONFIGURE:
    bad_state:
    case AV_SECURITY_CONTROL:
        r[0] = AV_HDR(rlabel, AV_PKT_SINGLE, AV_MSG_REJECT);
        if (sig == AV_START || sig == AV_SUSPEND)
            r[n++] = (len > 2) ? cmd[2] : 0;
        if (sig == AV_RECONFIGURE) r[n++] = 0x00;
        r[n++] = AV_ERR_BAD_STATE;
        break;
    default:
        r[0] = AV_HDR(rlabel, AV_PKT_SINGLE, AV_MSG_GEN_REJ);
        break;
    }
    (void)btlink_l2_send(s->link, scid, r, n);
}

static void avdtp_sig_rx(void *ud, unsigned scid, const unsigned char *d, int len)
{
    avdtp_session *s = (avdtp_session *)ud;

    if (!s || len < 2) return;
    if (s->in_cmd && scid == s->sig_scid) return;
    if ((d[0] & 0x03) == AV_MSG_COMMAND &&
        (((d[0] >> 2) & 0x03) == AV_PKT_SINGLE)) {
        avdtp_answer_remote(s, scid, d, len);
        return;
    }
}

static int avdtp_cmd_inner(avdtp_session *s, unsigned char signal,
                           const unsigned char *payload, int plen,
                           unsigned char *out, int out_max, int *out_len)
{
    unsigned char pkt[64];
    unsigned char rsp[256];
    unsigned char label = next_label(s);
    int n = 2 + (plen > 0 ? plen : 0);
    int tries, got;
    int sink_delay = 0;
    long deadline;

    if (n > (int)sizeof pkt) return -1;
    if (out_len) *out_len = 0;
    pkt[0] = AV_HDR(label, AV_PKT_SINGLE, AV_MSG_COMMAND);
    pkt[1] = (unsigned char)(signal & 0x3F);
    if (plen > 0) memcpy(pkt + 2, payload, (size_t)plen);

    for (tries = 0; tries < (s->quick ? 1 : AV_CMD_TRIES); tries++) {
        if (!btlink_l2_send(s->link, s->sig_scid, pkt, n)) {
            return -1;
        }
        deadline = now_ms() + (s->quick ? 1200 : AV_RSP_TIMEOUT_MS);
        while (now_ms() < deadline) {
            unsigned char rlabel, pkt_type, msg, sig;

            got = btlink_wait_rx(s->link, s->sig_scid, rsp, (int)sizeof rsp, 500);
            if (got < 2) {
                if (!btlink_chan_is_open(s->link, s->sig_scid)) {
                    return -1;
                }
                continue;
            }
            rlabel = (rsp[0] >> 4) & 0x0F;
            pkt_type = (rsp[0] >> 2) & 0x03;
            msg = rsp[0] & 0x03;
            sig = rsp[1] & 0x3F;
            if (pkt_type != AV_PKT_SINGLE && pkt_type != AV_PKT_END) {
                continue;
            }
            if (msg == AV_MSG_COMMAND) {
                if (signal == AV_SET_CONFIGURATION && sig == AV_DELAY_REPORT) sink_delay = 1;
                avdtp_answer_remote(s, s->sig_scid, rsp, got);
                continue;
            }
            if (rlabel != label) {
                continue;
            }
            if (msg != AV_MSG_GEN_REJ && sig != signal) {
                continue;
            }
            if (out && out_len) {
                int body = got - 2;
                if (body > out_max) body = out_max;
                if (body > 0) memcpy(out, rsp + 2, (size_t)body);
                *out_len = body > 0 ? body : 0;
            }
            if (msg == AV_MSG_ACCEPT) {
                return AV_MSG_ACCEPT;
            }
            if (msg == AV_MSG_REJECT && tries > 0 && sink_delay) {
                if (out_len) *out_len = 0;
                return AV_MSG_ACCEPT;
            }
            if (msg == AV_MSG_REJECT && tries > 0 && got > 2 &&
                rsp[got - 1] == AV_ERR_BAD_STATE) {
                if (out_len) *out_len = 0;
                return AV_MSG_ACCEPT;
            }
            return (int)msg;
        }
        if (sink_delay) {
            if (out_len) *out_len = 0;
            return AV_MSG_ACCEPT;
        }
    }
    return -1;
}

static int avdtp_cmd(avdtp_session *s, unsigned char signal,
                     const unsigned char *payload, int plen,
                     unsigned char *out, int out_max, int *out_len)
{
    int r;

    s->in_cmd = 1;
    r = avdtp_cmd_inner(s, signal, payload, plen, out, out_max, out_len);
    s->in_cmd = 0;
    return r;
}

static int parse_sbc_caps(const unsigned char *caps, int len, avdtp_sink_info *sink)
{
    int i = 0, found = 0;

    sink->delay_report = 0;
    while (i + 1 < len) {
        unsigned char cat = caps[i];
        unsigned char clen = caps[i + 1];
        if (i + 2 + clen > len) break;
        if (cat == AV_CAT_MEDIA_CODEC && clen >= 2) {
            unsigned char mt = caps[i + 2];
            unsigned char ct = caps[i + 3];
            unsigned char media = (unsigned char)((mt >> 4) & 0x0F);
            if (media == 0 && ct == 0 && clen >= 6) {
                memcpy(sink->sbc_caps, caps + i + 4, 4);
                sink->have_sbc = 1;
                sink->bitpool_min = caps[i + 6];
                sink->bitpool_max = caps[i + 7];
                found = 1;
            }
        } else if (cat == AV_CAT_DELAY_REPORTING) {
            sink->delay_report = 1;
        }
        i += 2 + clen;
    }
    return found;
}

static void parse_sep(const unsigned char *b, int *seid, int *in_use,
                      int *tsep, int *media)
{
    *seid = (b[0] >> 2) & 0x3F;
    *in_use = (b[0] >> 1) & 1;
    *tsep = (b[1] >> 3) & 1;
    *media = (b[1] >> 4) & 0x0F;
}

static int get_caps_for_seid(avdtp_session *s, int seid,
                             unsigned char *rsp, int rsp_max, int *rsp_len)
{
    unsigned char body[1];
    int msg;

    body[0] = (unsigned char)((seid & 0x3F) << 2);
    msg = avdtp_cmd(s, AV_GET_ALL_CAPABILITIES, body, 1, rsp, rsp_max, rsp_len);
    if (msg != AV_MSG_ACCEPT) {
        msg = avdtp_cmd(s, AV_GET_CAPABILITIES, body, 1, rsp, rsp_max, rsp_len);
    }
    return msg;
}

static int pick_sbc_config(avdtp_session *s, int want)
{
    const char *why = NULL;
    uint8_t caps[4];

    memcpy(caps, s->sink.sbc_caps, 4);
    caps[2] = (uint8_t)s->sink.bitpool_min;
    caps[3] = (uint8_t)s->sink.bitpool_max;
    if (!avdtp_sbc_pick(caps, want, s->no_xq, &s->codec, &why, s->held_codec, s->held_bp)) {
        return 0;
    }
    memcpy(s->sbc_cfg, s->codec.cfg, 4);
    s->bitpool = s->codec.start_bp;
    s->sink.sample_rate = 48000;
    s->sink.channels = 2;
    s->sink.joint_stereo = (s->sbc_cfg[0] & 0x01) != 0;
    return 1;
}

static int configure_and_start(avdtp_session *s);

int avdtp_setup(avdtp_session *s, btlink *link, unsigned avdtp_psm, int want_codec, int no_xq)
{
    unsigned char rsp[256];
    int rsp_len = 0;
    int i, nseid;
    int msg;
    int held_codec, held_bp;

    if (!s || !link) return 0;
    held_codec = s->held_codec;
    held_bp = s->held_bp;
    memset(s, 0, sizeof *s);
    s->held_codec = held_codec;
    s->held_bp = held_bp;
    s->want_codec = want_codec;
    s->no_xq = no_xq;
    s->link = link;
    s->psm = avdtp_psm ? avdtp_psm : AVDTP_PSM;
    s->int_seid = 1;
    s->rtp_ssrc = 0x48524247;
    s->rtp_seq = 1;
    s->rtp_ts = 0;

    {
        long w = now_ms() + 300;
        while (!(s->sig_scid = btlink_chan_find_inbound(link, s->psm)) && now_ms() < w)
            if (btlink_pump(link, 30) < 0) break;
    }
    if (s->sig_scid) {
        s->peer_opened = 1;
    } else {
        s->sig_scid = btlink_chan_open(link, s->psm, 12000);
    }
    if (!s->sig_scid) {
        unsigned in = btlink_chan_find_inbound(link, s->psm);
        if (in) {
            s->sig_scid = in;
            s->peer_opened = 1;
        }
    }
    if (!s->sig_scid) {
        return 0;
    }

    btlink_set_rx(link, s->sig_scid, avdtp_sig_rx, s);
    btlink_set_inbound_rx(link, s->psm, avdtp_sig_rx, s);
    if (s->peer_opened) {
        long w = now_ms() + 1000;
        while (now_ms() < w && !s->remote_cfg)
            if (btlink_pump(link, 30) < 0) break;
    }
    if (s->remote_cfg) {
        memset(&s->sink, 0, sizeof s->sink);
        s->sink.seid = s->remote_seid;
        memcpy(s->sink.sbc_caps, s->remote_sbc, 4);
        s->sink.bitpool_min = s->remote_sbc[2];
        s->sink.bitpool_max = s->remote_sbc[3];
        s->sink.have_sbc = 1;
        s->sink.delay_report = s->delay_on;
        if (!pick_sbc_config(s, s->want_codec)) {
            s->unsupported_format = 1;
            return 0;
        }
        return configure_and_start(s);
    }

    msg = avdtp_cmd(s, AV_DISCOVER, NULL, 0, rsp, (int)sizeof rsp, &rsp_len);
    if (msg != AV_MSG_ACCEPT || rsp_len < 2) {
        return 0;
    }

    {
        unsigned char disc[64];
        unsigned char caps[256];
        int caps_len = 0;
        int fallback_seid = -1;
        int picked = 0;

        if (rsp_len > (int)sizeof disc) rsp_len = (int)sizeof disc;
        memcpy(disc, rsp, (size_t)rsp_len);
        nseid = rsp_len / 2;
        s->sink.seid = -1;
        s->sink.have_sbc = 0;

        {
            int want_in_use;
            for (want_in_use = 0; want_in_use <= 1 && !picked; want_in_use++) {
                for (i = 0; i < nseid && !picked; i++) {
                    int seid, in_use, tsep, media;
                    parse_sep(disc + i * 2, &seid, &in_use, &tsep, &media);
                    if (tsep != 1 || media != 0) continue;
                    if (fallback_seid < 0) fallback_seid = seid;
                    if (in_use != want_in_use) continue;

                    memset(&s->sink, 0, sizeof s->sink);
                    s->sink.seid = seid;
                    msg = get_caps_for_seid(s, seid, caps, (int)sizeof caps, &caps_len);
                    if (msg != AV_MSG_ACCEPT) {
                        continue;
                    }
                    if (parse_sbc_caps(caps, caps_len, &s->sink)) {
                        picked = 1;
                        break;
                    }
                }
            }
        }

        if (!picked && fallback_seid >= 0) {
            memset(&s->sink, 0, sizeof s->sink);
            s->sink.seid = fallback_seid;
            s->sink.sbc_caps[0] = 0x3F;
            s->sink.sbc_caps[1] = 0xF5;
            s->sink.sbc_caps[2] = 2;
            s->sink.sbc_caps[3] = 53;
            s->sink.bitpool_min = 2;
            s->sink.bitpool_max = 53;
            s->sink.have_sbc = 1;
            picked = 1;
        }

        if (!picked) {
            for (i = 0; i < nseid && !picked; i++) {
                int seid, in_use, tsep, media;
                parse_sep(disc + i * 2, &seid, &in_use, &tsep, &media);
                memset(&s->sink, 0, sizeof s->sink);
                s->sink.seid = seid;
                msg = get_caps_for_seid(s, seid, caps, (int)sizeof caps, &caps_len);
                if (msg != AV_MSG_ACCEPT) continue;
                if (parse_sbc_caps(caps, caps_len, &s->sink)) {
                    picked = 1;
                }
            }
        }

        if (!picked) {
            return 0;
        }
    }

    if (!pick_sbc_config(s, s->want_codec)) {
        s->unsupported_format = 1;
        return 0;
    }

    return configure_and_start(s);
}

static int configure_and_start(avdtp_session *s)
{
    btlink *link = s->link;
    unsigned char body[64], rsp[256];
    int rsp_len = 0;
    int msg;

    if (s->remote_cfg) {
        memcpy(s->sbc_cfg, s->remote_sbc, 4);
        s->sink.joint_stereo = (s->sbc_cfg[0] & 0x01) != 0;
        s->bitpool_lo = s->sbc_cfg[2];
        s->bitpool_hi = s->sbc_cfg[3];
        if (s->bitpool < s->bitpool_lo) s->bitpool = s->bitpool_lo;
        if (s->bitpool > s->bitpool_hi) s->bitpool = s->bitpool_hi;
        s->configured = 1;
        goto open_step;
    }
    {
        int n = 0, co;
        body[n++] = (unsigned char)(s->sink.seid << 2);
        body[n++] = (unsigned char)(s->int_seid << 2);
        body[n++] = AV_CAT_MEDIA_TRANSPORT;
        body[n++] = 0x00;
        body[n++] = AV_CAT_MEDIA_CODEC;
        body[n++] = 0x06;
        body[n++] = 0x00;
        body[n++] = 0x00;
        co = n;
        memcpy(body + n, s->sbc_cfg, 4);
        n += 4;
        s->delay_on = 0;
        s->sink_delay_x10 = 0;
        s->delay_reports = 0;
        if (s->sink.delay_report) {
            body[n++] = AV_CAT_DELAY_REPORTING;
            body[n++] = 0x00;
            s->delay_on = 1;
        }
        msg = avdtp_cmd(s, AV_SET_CONFIGURATION, body, n, rsp, (int)sizeof rsp, &rsp_len);
        if (msg != AV_MSG_ACCEPT && s->delay_on) {
            n -= 2;
            s->delay_on = 0;
            msg = avdtp_cmd(s, AV_SET_CONFIGURATION, body, n, rsp, (int)sizeof rsp, &rsp_len);
        }
        if (msg != AV_MSG_ACCEPT && s->codec.codec != BTA_CODEC_SBC &&
            pick_sbc_config(s, BTA_CODEC_SBC)) {
            memcpy(body + co, s->sbc_cfg, 4);
            msg = avdtp_cmd(s, AV_SET_CONFIGURATION, body, n, rsp, (int)sizeof rsp, &rsp_len);
        }
        if (msg != AV_MSG_ACCEPT && s->sbc_cfg[2] != s->sbc_cfg[3]) {
            s->sbc_cfg[2] = s->sbc_cfg[3] = (unsigned char)s->bitpool;
            memcpy(body + co, s->sbc_cfg, 4);
            msg = avdtp_cmd(s, AV_SET_CONFIGURATION, body, n, rsp, (int)sizeof rsp, &rsp_len);
        }
        if (msg != AV_MSG_ACCEPT) {
            return 0;
        }
        s->bitpool_lo = s->sbc_cfg[2];
        s->bitpool_hi = s->sbc_cfg[3];
        s->configured = 1;
    }

open_step:
    if (s->remote_cfg && !s->remote_open) {
        long w = now_ms() + 300;
        while (now_ms() < w && !s->remote_open)
            if (btlink_pump(link, 20) < 0) break;
    }
    if (!s->remote_open) {
        body[0] = (unsigned char)(s->sink.seid << 2);
        msg = avdtp_cmd(s, AV_OPEN, body, 1, rsp, (int)sizeof rsp, &rsp_len);
        if (msg != AV_MSG_ACCEPT) {
            return 0;
        }
    } else {
        long w = now_ms() + 1500;
        while (now_ms() < w &&
               !(s->media_scid = btlink_chan_find_inbound_other(link, s->psm, s->sig_scid)))
            if (btlink_pump(link, 20) < 0) break;
        if (s->media_scid) {
            goto start_step;
        }
    }

    btlink_close_inbound_sdp(link);
    {
        long settle = now_ms() + 80;
        while (now_ms() < settle)
            if (btlink_pump(link, 20) < 0) break;
    }
    s->media_scid = btlink_chan_open(link, s->psm, 16000);
    if (!s->media_scid) {
        long settle = now_ms() + 150;
        while (now_ms() < settle)
            if (btlink_pump(link, 20) < 0) break;
        if (!btlink_chan_is_open(link, s->sig_scid)) {
            return 0;
        }
        s->media_scid = btlink_chan_open(link, s->psm, 16000);
    }
    if (!s->media_scid) {
        return 0;
    }

start_step:
    body[0] = (unsigned char)(s->sink.seid << 2);
    msg = avdtp_cmd(s, AV_START, body, 1, rsp, (int)sizeof rsp, &rsp_len);
    if (msg != AV_MSG_ACCEPT) {
        return 0;
    }
    s->streaming = 1;
    return 1;
}

int avdtp_send_media(avdtp_session *s, const unsigned char *sbc_frames, int len,
                     int samples_in_packet, int n_sbc_frames)
{
    unsigned char pkt[HCI_PKT_MAX];
    int n;
    uint16_t seq0;
    uint32_t ts0;

    if (!s || !s->streaming || !s->media_scid || len <= 0) return 0;
    seq0 = s->rtp_seq;
    ts0 = s->rtp_ts;
    n = avdtp_build_media(s, sbc_frames, len, samples_in_packet, n_sbc_frames,
                          pkt, (int)sizeof pkt);
    if (n <= 0) {
        return 0;
    }
    if (!btlink_l2_send_media(s->link, s->media_scid, pkt, n)) {
        s->rtp_seq = seq0;
        s->rtp_ts = ts0;
        return 0;
    }
    avdtp_dump_packet(s, pkt, n);
    return 1;
}

int avdtp_rebind(avdtp_session *s)
{
    unsigned char body[1], rsp[64];
    int rsp_len = 0, st;

    if (!s || !s->link || !s->streaming || !s->sig_scid) return 0;
    body[0] = (unsigned char)(s->sink.seid << 2);
    (void)avdtp_cmd(s, AV_SUSPEND, body, 1, rsp, (int)sizeof rsp, &rsp_len);
    st = avdtp_cmd(s, AV_START, body, 1, rsp, (int)sizeof rsp, &rsp_len);
    return st == AV_MSG_ACCEPT;
}

void avdtp_teardown(avdtp_session *s)
{
    unsigned char body[1], rsp[64];
    int rsp_len = 0;

    if (!s || !s->link) return;
    avdtp_dump_close(s);
    btlink_set_inbound_rx(s->link, s->psm, NULL, NULL);
    if ((s->streaming || s->configured) && s->sig_scid && !s->remote_closed &&
        btlink_is_up(s->link)) {
        s->quick = 1;
        body[0] = (unsigned char)(s->sink.seid << 2);
        (void)avdtp_cmd(s, AV_CLOSE, body, 1, rsp, (int)sizeof rsp, &rsp_len);
    }
    s->streaming = 0;
    s->configured = 0;
    s->remote_closed = 0;
    s->remote_cfg = 0;
    s->remote_open = 0;
    if (s->media_scid) btlink_chan_close(s->link, s->media_scid);
    if (s->sig_scid) btlink_chan_close(s->link, s->sig_scid);
    s->media_scid = s->sig_scid = 0;
}

int avdtp_switch_codec(avdtp_session *s, int want_codec, int no_xq)
{
    unsigned char body[1], rsp[64];
    int rsp_len = 0, msg;

    if (!s || !s->link || !s->sig_scid) return 0;
    if (!btlink_chan_is_open(s->link, s->sig_scid)) {
        return 0;
    }
    avdtp_dump_close(s);
    if (s->configured && !s->remote_closed) {
        body[0] = (unsigned char)(s->sink.seid << 2);
        msg = avdtp_cmd(s, AV_CLOSE, body, 1, rsp, (int)sizeof rsp, &rsp_len);
        if (msg != AV_MSG_ACCEPT) {
            (void)avdtp_cmd(s, AV_ABORT, body, 1, rsp, (int)sizeof rsp, &rsp_len);
        }
    }
    s->streaming = 0;
    s->configured = 0;
    s->remote_closed = 0;
    s->remote_cfg = 0;
    s->remote_seid = 0;
    s->remote_open = 0;
    s->delay_on = 0;
    s->sink_delay_x10 = 0;
    s->delay_reports = 0;
    s->bitpool_lo = 0;
    s->bitpool_hi = 0;
    if (s->media_scid) {
        btlink_chan_close(s->link, s->media_scid);
        s->media_scid = 0;
    }
    {
        long w = now_ms() + 200;
        while (now_ms() < w)
            if (btlink_pump(s->link, 20) < 0) return 0;
    }
    if (!btlink_chan_is_open(s->link, s->sig_scid)) {
        return 0;
    }
    s->want_codec = want_codec;
    s->no_xq = no_xq;
    s->rtp_seq = 1;
    s->rtp_ts = 0;
    if (!pick_sbc_config(s, want_codec))
        return 0;
    return configure_and_start(s);
}
