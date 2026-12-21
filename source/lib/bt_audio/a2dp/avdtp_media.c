/* Bluetooth audio for AniketosHEN.
 * Ported from HearBridge-PS5 (https://github.com/X-F1REBALL-X/HearBridge-PS5),
 * Copyright (C) 2026 X-F1REBALL-X, licensed under GPL-3.0-or-later. */
#include "avdtp.h"
#include "hsprefs.h"

#include <stdio.h>
#include <string.h>

int avdtp_sbc_pick_mode(unsigned char caps0, int *joint, const char **why)
{
    unsigned char out = 0x10;

    *joint = 0;
    *why = NULL;
    if (!(caps0 & 0x10)) {
        *why = (caps0 & 0x20) ? "the headset takes 44.1 kHz but not 48 kHz (no resampler)"
                              : "the headset takes neither 44.1 nor 48 kHz";
        return 0;
    }
    if (caps0 & 0x01) {
        out |= 0x01;
        *joint = 1;
    } else if (caps0 & 0x02) {
        out |= 0x02;
    } else if (caps0 & 0x04) {
        out |= 0x04;
    } else {
        *why = (caps0 & 0x08) ? "the headset takes mono only (no downmix)"
                              : "the headset takes no stereo mode";
        return 0;
    }
    return out;
}

int avdtp_sbc_pick(const uint8_t caps[4], int want, int no_xq, avdtp_codec_pick *o,
                   const char **why, int held_codec, int held_bp)
{
    int joint = 0;
    int lo = caps[2];
    int hi = caps[3];
    unsigned char c1 = caps[1];
    unsigned char out0;
    unsigned char out1 = 0;

    memset(o, 0, sizeof *o);
    out0 = (unsigned char)avdtp_sbc_pick_mode(caps[0], &joint, why);
    if (!out0) return 0;
    if (lo < 2) lo = 2;
    if (hi < lo) hi = lo;

    if (c1 & 0x10) out1 |= 0x10;
    else if (c1 & 0x20) out1 |= 0x20;
    else if (c1 & 0x40) out1 |= 0x40;
    else out1 |= 0x80;
    out1 |= (c1 & 0x04) ? 0x04 : 0x08;
    out1 |= (c1 & 0x01) ? 0x01 : 0x02;

    o->avail = 1 << BTA_CODEC_SBC;
    if ((c1 & 0x10) && (c1 & 0x04)) {
        if (hi > 53 && (out0 & 0x03)) o->avail |= 1 << BTA_CODEC_SBC_HQ;
        if ((caps[0] & 0x04) && hi >= BTA_XQ_MIN_BP) o->avail |= 1 << BTA_CODEC_SBC_XQ;
    }

    if (want == BTA_CODEC_AUTO) want = BTA_CODEC_SBC;
    else if (want < BTA_CODEC_SBC || want >= BTA_CODEC_N || !(o->avail & (1 << want)))
        want = BTA_CODEC_SBC;

    (void)no_xq;

    o->codec = want;
    o->cfg[1] = out1;
    o->cfg[2] = (unsigned char)lo;
    if (want == BTA_CODEC_SBC_XQ) {
        o->cfg[0] = 0x10 | 0x04;
        o->ceil = hi < BTA_XQ_CEIL ? hi : BTA_XQ_CEIL;
        o->name = "SBC-XQ";
    } else if (want == BTA_CODEC_SBC_HQ) {
        o->cfg[0] = out0;
        o->ceil = hi < BTA_HQ_MAX_BP ? hi : BTA_HQ_MAX_BP;
        o->name = "SBC HQ";
    } else {
        o->cfg[0] = out0;
        o->ceil = hi < 53 ? hi : 53;
        o->name = "SBC";
    }
    if (o->ceil < lo) o->ceil = lo;
    o->cfg[3] = (unsigned char)o->ceil;
    o->start_bp = 35 < o->ceil ? 35 : o->ceil;
    if (held_codec == want && held_bp >= lo && held_bp <= o->ceil) o->start_bp = held_bp;
    if (o->start_bp < lo) o->start_bp = lo;
    return 1;
}

int avdtp_build_media(avdtp_session *s, const unsigned char *sbc_frames, int len,
                      int samples_in_packet, int n_sbc_frames,
                      unsigned char *pkt, int pkt_max)
{
    int nf;

    if (!s || !sbc_frames || !pkt || len <= 0 || pkt_max < 13 || len > pkt_max - 13) return 0;
    nf = n_sbc_frames > 0 ? n_sbc_frames : 1;
    if (nf > 15) nf = 15;

    pkt[0] = 0x80;
    pkt[1] = 0x60;
    pkt[2] = (unsigned char)(s->rtp_seq >> 8);
    pkt[3] = (unsigned char)s->rtp_seq;
    pkt[4] = (unsigned char)(s->rtp_ts >> 24);
    pkt[5] = (unsigned char)(s->rtp_ts >> 16);
    pkt[6] = (unsigned char)(s->rtp_ts >> 8);
    pkt[7] = (unsigned char)s->rtp_ts;
    pkt[8] = (unsigned char)(s->rtp_ssrc >> 24);
    pkt[9] = (unsigned char)(s->rtp_ssrc >> 16);
    pkt[10] = (unsigned char)(s->rtp_ssrc >> 8);
    pkt[11] = (unsigned char)s->rtp_ssrc;
    pkt[12] = (unsigned char)(nf & 0x0F);
    memcpy(pkt + 13, sbc_frames, (size_t)len);
    s->rtp_seq++;
    s->rtp_ts += (uint32_t)(samples_in_packet > 0 ? samples_in_packet : 128);
    return 13 + len;
}

int avdtp_dump_open(avdtp_session *s, const char *path, int max_pkts)
{
    FILE *f;

    if (!s || !path) return 0;
    if (s->dump) avdtp_dump_close(s);
    f = fopen(path, "wb");
    if (!f) return 0;
    if (fwrite("HBMD1\n", 1, 6, f) != 6 || fwrite(s->sbc_cfg, 1, 4, f) != 4) {
        fclose(f);
        return 0;
    }
    s->dump = f;
    s->dump_left = max_pkts;
    return 1;
}

void avdtp_dump_packet(avdtp_session *s, const unsigned char *p, int n)
{
    unsigned char h[2];
    FILE *f;

    if (!s || !s->dump || !p || n <= 0) return;
    if (n > 0xFFFF) return;
    if (s->dump_left <= 0) {
        avdtp_dump_close(s);
        return;
    }
    f = (FILE *)s->dump;
    h[0] = (unsigned char)n;
    h[1] = (unsigned char)(n >> 8);
    fwrite(h, 1, 2, f);
    fwrite(p, 1, (size_t)n, f);
    if (--s->dump_left <= 0) avdtp_dump_close(s);
}

void avdtp_dump_close(avdtp_session *s)
{
    if (s && s->dump) {
        fclose((FILE *)s->dump);
        s->dump = NULL;
    }
}
