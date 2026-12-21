/* Bluetooth audio for AniketosHEN.
 * Ported from HearBridge-PS5 (https://github.com/X-F1REBALL-X/HearBridge-PS5),
 * Copyright (C) 2026 X-F1REBALL-X, licensed under GPL-3.0-or-later.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "sbc.h"
#include "sbc_enc.h"
#include <limits.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

static const int8_t loudness_offset4[4][4] = {
    { -1, -2, -2, -2 }, { 0, 0, 0, 0 }, { 0, 0, 0, 0 }, { 0, 1, 1, 1 },
};

static const int8_t loudness_offset8[8][4] = {
    { -2, -3, -4, -4 }, { 0, 0, 0, 0 }, { 0, 0, 0, 0 }, { 0, 0, 0, 0 },
    { 0, 0, 0, 0 },     { 0, 0, 0, 0 }, { 0, 1, 1, 1 }, { 1, 2, 2, 2 },
};

static const double proto4_40[40] = {
     0.00000000E+00,  5.36548976E-04,  1.49188357E-03,  2.73370904E-03,
     3.83720193E-03,  3.89205149E-03,  1.86581691E-03, -3.06012286E-03,
     1.09137620E-02,  2.04385087E-02,  2.88757392E-02,  3.21939290E-02,
     2.58767811E-02,  6.13245186E-03, -2.88217274E-02, -7.76463494E-02,
     1.35593274E-01,  1.94987841E-01,  2.46636662E-01,  2.81828203E-01,
     2.94315332E-01,  2.81828203E-01,  2.46636662E-01,  1.94987841E-01,
    -1.35593274E-01, -7.76463494E-02, -2.88217274E-02,  6.13245186E-03,
     2.58767811E-02,  3.21939290E-02,  2.88757392E-02,  2.04385087E-02,
    -1.09137620E-02, -3.06012286E-03,  1.86581691E-03,  3.89205149E-03,
     3.83720193E-03,  2.73370904E-03,  1.49188357E-03,  5.36548976E-04,
};

static const double proto8_80[80] = {
     0.00000000E+00,  1.56575398E-04,  3.43256425E-04,  5.54620202E-04,
     8.23919506E-04,  1.13992507E-03,  1.47640169E-03,  1.78371725E-03,
     2.01182542E-03,  2.10371989E-03,  1.99454554E-03,  1.61656283E-03,
     9.02154502E-04, -1.78805361E-04, -1.64973098E-03, -3.49717454E-03,
     5.65949473E-03,  8.02941163E-03,  1.04584443E-02,  1.27472335E-02,
     1.46525263E-02,  1.59045603E-02,  1.62208471E-02,  1.53184106E-02,
     1.29371806E-02,  8.85757540E-03,  2.92408442E-03, -4.91578024E-03,
    -1.46404076E-02, -2.61098752E-02, -3.90751381E-02, -5.31873032E-02,
     6.79989431E-02,  8.29847578E-02,  9.75753918E-02,  1.11196689E-01,
     1.23264548E-01,  1.33264415E-01,  1.40753505E-01,  1.45389847E-01,
     1.46955068E-01,  1.45389847E-01,  1.40753505E-01,  1.33264415E-01,
     1.23264548E-01,  1.11196689E-01,  9.75753918E-02,  8.29847578E-02,
    -6.79989431E-02, -5.31873032E-02, -3.90751381E-02, -2.61098752E-02,
    -1.46404076E-02, -4.91578024E-03,  2.92408442E-03,  8.85757540E-03,
     1.29371806E-02,  1.53184106E-02,  1.62208471E-02,  1.59045603E-02,
     1.46525263E-02,  1.27472335E-02,  1.04584443E-02,  8.02941163E-03,
    -5.65949473E-03, -3.49717454E-03, -1.64973098E-03, -1.78805361E-04,
     9.02154502E-04,  1.61656283E-03,  1.99454554E-03,  2.10371989E-03,
     2.01182542E-03,  1.78371725E-03,  1.47640169E-03,  1.13992507E-03,
     8.23919506E-04,  5.54620202E-04,  3.43256425E-04,  1.56575398E-04,
};

static double matrix4[4][8];
static double matrix8[8][16];
static int matrices_ready;

static void build_matrices(void)
{
    int i, k;

    if (matrices_ready) return;
    for (i = 0; i < 4; i++)
        for (k = 0; k < 8; k++)
            matrix4[i][k] = cos((i + 0.5) * (k - 2) * M_PI / 4.0);
    for (i = 0; i < 8; i++)
        for (k = 0; k < 16; k++)
            matrix8[i][k] = cos((i + 0.5) * (k - 4) * M_PI / 8.0);
    matrices_ready = 1;
}

static int max_bitpool(const bta_sbc_state *st)
{
    int limit = (st->mode == BTA_SBC_MONO || st->mode == BTA_SBC_DUAL)
                ? 16 * st->nsub : 32 * st->nsub;

    return limit > 250 ? 250 : limit;
}

int bta_sbc_channels(const bta_sbc_state *st)
{
    return st->mode == BTA_SBC_MONO ? 1 : 2;
}

int bta_sbc_setup(bta_sbc_state *st)
{
    if (!st) return -1;
    if (st->fs_code < 0 || st->fs_code > 3) return -1;
    if (st->mode < 0 || st->mode > 3) return -1;
    if (st->alloc != BTA_SBC_LOUDNESS && st->alloc != BTA_SBC_SNR) return -1;
    if (st->nsub != 4 && st->nsub != 8) return -1;
    if (st->nblocks != 4 && st->nblocks != 8 && st->nblocks != 12 &&
        st->nblocks != 16) return -1;
    if (st->bitpool < 2 || st->bitpool > max_bitpool(st)) return -1;
    memset(st->hist, 0, sizeof st->hist);
    build_matrices();
    return 0;
}

size_t bta_sbc_frame_len(const bta_sbc_state *st)
{
    int channels = bta_sbc_channels(st);
    int bits;

    if (st->mode == BTA_SBC_MONO || st->mode == BTA_SBC_DUAL) {
        bits = st->nblocks * channels * st->bitpool;
    } else {
        bits = (st->mode == BTA_SBC_JOINT ? st->nsub : 0) +
               st->nblocks * st->bitpool;
    }
    return (size_t)(4 + (4 * st->nsub * channels) / 8 + (bits + 7) / 8);
}

size_t bta_sbc_pcm_bytes(const bta_sbc_state *st)
{
    return (size_t)st->nblocks * (size_t)st->nsub *
           (size_t)bta_sbc_channels(st) * sizeof(int16_t);
}

uint8_t bta_sbc_crc8(const uint8_t *buf, size_t nbits)
{
    uint8_t reg = 0x0F;
    size_t i;

    for (i = 0; i < nbits; i++) {
        int in = (buf[i >> 3] >> (7 - (i & 7))) & 1;
        int fb = ((reg >> 7) & 1) ^ in;

        reg = (uint8_t)(reg << 1);
        if (fb) reg ^= 0x1D;
    }
    return reg;
}

typedef struct {
    uint8_t *p;
    size_t pos;
} bit_writer;

static void write_bits(bit_writer *w, unsigned value, int count)
{
    while (count-- > 0) {
        if ((value >> count) & 1)
            w->p[w->pos >> 3] |= (uint8_t)(0x80u >> (w->pos & 7));
        w->pos++;
    }
}

static void analyze_block(bta_sbc_state *st, int ch, const double *in,
                          double *out)
{
    const int nsub = st->nsub;
    const int hist_len = 10 * nsub;
    const double *coef = (nsub == 4) ? proto4_40 : proto8_80;
    double *hist = st->hist[ch];
    double y[16];
    int i, k;

    memmove(hist + nsub, hist, (size_t)(hist_len - nsub) * sizeof *hist);
    for (i = 0; i < nsub; i++)
        hist[nsub - 1 - i] = in[i];

    for (i = 0; i < 2 * nsub; i++) {
        double acc = 0.0;

        for (k = 0; k < 5; k++)
            acc += coef[i + k * 2 * nsub] * hist[i + k * 2 * nsub];
        y[i] = acc;
    }
    for (i = 0; i < nsub; i++) {
        double acc = 0.0;

        for (k = 0; k < 2 * nsub; k++)
            acc += (nsub == 4 ? matrix4[i][k] : matrix8[i][k]) * y[k];
        out[i] = acc;
    }
}

static int scale_factor_for(double maxabs)
{
    int sf = 0;

    while (sf < 15 && maxabs >= (double)(2u << sf)) sf++;
    return sf;
}

static void compute_bitneed(const bta_sbc_state *st, const int *sf, int *need)
{
    int sb;

    for (sb = 0; sb < st->nsub; sb++) {
        if (st->alloc == BTA_SBC_SNR) {
            need[sb] = sf[sb];
        } else if (sf[sb] == 0) {
            need[sb] = -5;
        } else {
            int offset = (st->nsub == 4)
                         ? loudness_offset4[sb][st->fs_code]
                         : loudness_offset8[sb][st->fs_code];
            int loud = sf[sb] - offset;

            need[sb] = loud > 0 ? loud / 2 : loud;
        }
    }
}

static void allocate_bits(const bta_sbc_state *st, int nch, int sf[][8],
                          int bits[][8])
{
    int need[2][8];
    int c, sb, maxneed = 0, bitcount = 0, slicecount = 0, slice;
    const int nsub = st->nsub;
    const int pool = st->bitpool;

    for (c = 0; c < nch; c++) {
        compute_bitneed(st, sf[c], need[c]);
        for (sb = 0; sb < nsub; sb++)
            if (need[c][sb] > maxneed) maxneed = need[c][sb];
    }

    slice = maxneed + 1;
    do {
        slice--;
        bitcount += slicecount;
        slicecount = 0;
        for (c = 0; c < nch; c++) {
            for (sb = 0; sb < nsub; sb++) {
                int n = need[c][sb];

                if (n > slice + 1 && n < slice + 16) slicecount++;
                else if (n == slice + 1) slicecount += 2;
            }
        }
    } while (bitcount + slicecount < pool);
    if (bitcount + slicecount == pool) {
        bitcount += slicecount;
        slice--;
    }

    for (c = 0; c < nch; c++) {
        for (sb = 0; sb < nsub; sb++) {
            int b = need[c][sb] - slice;

            bits[c][sb] = (need[c][sb] < slice + 2) ? 0
                          : (b > 16 ? 16 : b);
        }
    }

    c = 0;
    sb = 0;
    while (bitcount < pool && sb < nsub) {
        if (bits[c][sb] >= 2 && bits[c][sb] < 16) {
            bits[c][sb]++;
            bitcount++;
        } else if (need[c][sb] == slice + 1 && pool > bitcount + 1) {
            bits[c][sb] = 2;
            bitcount += 2;
        }
        if (++c >= nch) {
            c = 0;
            sb++;
        }
    }
    c = 0;
    sb = 0;
    while (bitcount < pool && sb < nsub) {
        if (bits[c][sb] < 16) {
            bits[c][sb]++;
            bitcount++;
        }
        if (++c >= nch) {
            c = 0;
            sb++;
        }
    }
}

static unsigned quantize(double sample, int sf, int nbits)
{
    double scale = (double)(2u << sf);
    unsigned levels = (1u << nbits) - 1u;
    double q = floor(((sample / scale) + 1.0) * (double)levels / 2.0 + 0.5);

    if (q < 0.0) q = 0.0;
    if (q > (double)levels) q = (double)levels;
    return (unsigned)q;
}

int bta_sbc_encode_frame(bta_sbc_state *st, const int16_t *pcm,
                         uint8_t *out, size_t out_max)
{
    double subband[16][2][8];
    double input[8];
    int sf[2][8], bits[2][8], join[8] = { 0 };
    int channels, nsub, nblocks, blk, c, s, i;
    size_t frame_len;
    bit_writer writer;

    if (!st || !pcm || !out) return -1;
    channels = bta_sbc_channels(st);
    nsub = st->nsub;
    nblocks = st->nblocks;
    frame_len = bta_sbc_frame_len(st);
    if (out_max < frame_len) return -1;

    for (blk = 0; blk < nblocks; blk++) {
        for (c = 0; c < channels; c++) {
            for (i = 0; i < nsub; i++)
                input[i] = (double)pcm[(blk * nsub + i) * channels + c];
            analyze_block(st, c, input, subband[blk][c]);
        }
    }

    for (c = 0; c < channels; c++) {
        for (s = 0; s < nsub; s++) {
            double maxabs = 0.0;

            for (blk = 0; blk < nblocks; blk++) {
                double mag = fabs(subband[blk][c][s]);

                if (mag > maxabs) maxabs = mag;
            }
            sf[c][s] = scale_factor_for(maxabs);
        }
    }

    if (st->mode == BTA_SBC_JOINT) {
        for (s = 0; s < nsub - 1; s++) {
            double max_mid = 0.0, max_side = 0.0;
            int sf_mid, sf_side;

            for (blk = 0; blk < nblocks; blk++) {
                double mid = (subband[blk][0][s] + subband[blk][1][s]) * 0.5;
                double side = (subband[blk][0][s] - subband[blk][1][s]) * 0.5;
                double mid_mag = fabs(mid);
                double side_mag = fabs(side);

                if (mid_mag > max_mid) max_mid = mid_mag;
                if (side_mag > max_side) max_side = side_mag;
            }
            sf_mid = scale_factor_for(max_mid);
            sf_side = scale_factor_for(max_side);
            if (sf[0][s] + sf[1][s] > sf_mid + sf_side) {
                join[s] = 1;
                sf[0][s] = sf_mid;
                sf[1][s] = sf_side;
                for (blk = 0; blk < nblocks; blk++) {
                    double left = subband[blk][0][s];
                    double right = subband[blk][1][s];

                    subband[blk][0][s] = (left + right) * 0.5;
                    subband[blk][1][s] = (left - right) * 0.5;
                }
            }
        }
    }

    if (st->mode == BTA_SBC_STEREO || st->mode == BTA_SBC_JOINT) {
        allocate_bits(st, 2, sf, bits);
    } else {
        for (c = 0; c < channels; c++)
            allocate_bits(st, 1, &sf[c], &bits[c]);
    }

    memset(out, 0, frame_len);
    writer.p = out;
    writer.pos = 0;
    write_bits(&writer, 0x9C, 8);
    write_bits(&writer, (unsigned)st->fs_code, 2);
    write_bits(&writer, (unsigned)(nblocks / 4 - 1), 2);
    write_bits(&writer, (unsigned)st->mode, 2);
    write_bits(&writer, (unsigned)st->alloc, 1);
    write_bits(&writer, nsub == 8 ? 1u : 0u, 1);
    write_bits(&writer, (unsigned)st->bitpool, 8);
    write_bits(&writer, 0, 8);
    if (st->mode == BTA_SBC_JOINT) {
        for (s = 0; s < nsub - 1; s++)
            write_bits(&writer, (unsigned)join[s], 1);
        write_bits(&writer, 0, 1);
    }
    for (c = 0; c < channels; c++)
        for (s = 0; s < nsub; s++)
            write_bits(&writer, (unsigned)sf[c][s], 4);

    {
        uint8_t crc_input[2 + 1 + 8];
        size_t crc_bits = writer.pos - 16;
        size_t tail_bits = writer.pos - 32;
        size_t b;

        memset(crc_input, 0, sizeof crc_input);
        crc_input[0] = out[1];
        crc_input[1] = out[2];
        for (b = 0; b < tail_bits; b++) {
            size_t src = 32 + b;
            size_t dst = 16 + b;

            if ((out[src >> 3] >> (7 - (src & 7))) & 1)
                crc_input[dst >> 3] |= (uint8_t)(0x80u >> (dst & 7));
        }
        out[3] = bta_sbc_crc8(crc_input, crc_bits);
    }

    for (blk = 0; blk < nblocks; blk++)
        for (c = 0; c < channels; c++)
            for (s = 0; s < nsub; s++)
                if (bits[c][s])
                    write_bits(&writer,
                               quantize(subband[blk][c][s], sf[c][s],
                                        bits[c][s]),
                               bits[c][s]);

    return (int)frame_len;
}

enum {
    PCM_PENDING_BYTES = 8192,
    MAX_FRAME_PCM_SAMPLES = 16 * 8 * 2,
};

struct sbc_encoder {
    bta_sbc_state st;
    size_t codesize;
    size_t framelen;
    int samples_per_frame;
    int bitpool_min;
    int bitpool_max;
    unsigned char pcm_pending[PCM_PENDING_BYTES];
    int pending_bytes;
};

static int pick_bit(unsigned value, const unsigned *masks, const int *vals, int n)
{
    int i;

    for (i = 0; i < n; i++)
        if (value & masks[i]) return vals[i];
    return -1;
}

static int config_from_ie(bta_sbc_state *st, const uint8_t ie[4], int bitpool,
                          int *bitpool_min, int *bitpool_max)
{
    static const unsigned fs_masks[] = { 0x10, 0x20, 0x40, 0x80 };
    static const int fs_values[] = {
        BTA_SBC_FS_48K, BTA_SBC_FS_44K1, BTA_SBC_FS_32K, BTA_SBC_FS_16K
    };
    static const unsigned ch_masks[] = { 0x01, 0x02, 0x04, 0x08 };
    static const int ch_values[] = {
        BTA_SBC_JOINT, BTA_SBC_STEREO, BTA_SBC_DUAL, BTA_SBC_MONO
    };
    static const unsigned bl_masks[] = { 0x10, 0x20, 0x40, 0x80 };
    static const int bl_values[] = { 16, 12, 8, 4 };
    static const unsigned sb_masks[] = { 0x04, 0x08 };
    static const int sb_values[] = { 8, 4 };
    static const unsigned al_masks[] = { 0x01, 0x02 };
    static const int al_values[] = { BTA_SBC_LOUDNESS, BTA_SBC_SNR };
    int lo = ie[2], hi = ie[3];
    int limit;

    st->fs_code = pick_bit(ie[0] >> 4 << 4, fs_masks, fs_values, 4);
    st->mode = pick_bit(ie[0] & 0x0F, ch_masks, ch_values, 4);
    st->nblocks = pick_bit(ie[1] & 0xF0, bl_masks, bl_values, 4);
    st->nsub = pick_bit(ie[1] & 0x0C, sb_masks, sb_values, 2);
    st->alloc = pick_bit(ie[1] & 0x03, al_masks, al_values, 2);
    if (st->fs_code < 0 || st->mode < 0 || st->nblocks < 0 ||
        st->nsub < 0 || st->alloc < 0 || hi < 2)
        return -1;
    if (lo < 2) lo = 2;
    limit = max_bitpool(st);
    if (lo > hi || lo > limit) return -1;
    if (hi > limit) hi = limit;
    st->bitpool = (bitpool > 0) ? bitpool : hi;
    if (st->bitpool > hi) st->bitpool = hi;
    if (st->bitpool < lo) st->bitpool = lo;
    *bitpool_min = lo;
    *bitpool_max = hi;
    return 0;
}

sbc_encoder *sbc_encoder_open(const sbc_config *cfg)
{
    sbc_encoder *e;
    int min_bp = 2, max_bp;

    if (!cfg) return NULL;
    e = calloc(1, sizeof *e);
    if (!e) return NULL;

    if (cfg->have_a2dp_ie) {
        if (config_from_ie(&e->st, cfg->a2dp_ie, cfg->bitpool,
                           &min_bp, &max_bp) != 0) {
            free(e);
            return NULL;
        }
    } else {
        if (cfg->sample_rate >= 48000) e->st.fs_code = BTA_SBC_FS_48K;
        else if (cfg->sample_rate >= 44100) e->st.fs_code = BTA_SBC_FS_44K1;
        else if (cfg->sample_rate >= 32000) e->st.fs_code = BTA_SBC_FS_32K;
        else if (cfg->sample_rate >= 16000) e->st.fs_code = BTA_SBC_FS_16K;
        else e->st.fs_code = BTA_SBC_FS_44K1;
        e->st.nsub = (cfg->subbands == 4) ? 4 : 8;
        e->st.nblocks = (cfg->blocks == 4 || cfg->blocks == 8 ||
                         cfg->blocks == 12) ? cfg->blocks : 16;
        if (cfg->channels <= 1) e->st.mode = BTA_SBC_MONO;
        else if (cfg->joint_stereo) e->st.mode = BTA_SBC_JOINT;
        else e->st.mode = BTA_SBC_STEREO;
        e->st.alloc = cfg->allocation ? BTA_SBC_SNR : BTA_SBC_LOUDNESS;
        e->st.bitpool = cfg->bitpool > 0 ? cfg->bitpool : 35;
    }
    if (bta_sbc_setup(&e->st) != 0) {
        free(e);
        return NULL;
    }
    if (!cfg->have_a2dp_ie)
        max_bp = max_bitpool(&e->st);
    e->bitpool_min = min_bp;
    e->bitpool_max = max_bp;
    e->codesize = bta_sbc_pcm_bytes(&e->st);
    e->framelen = bta_sbc_frame_len(&e->st);
    e->samples_per_frame = e->st.nblocks * e->st.nsub;
    return e;
}

void sbc_encoder_close(sbc_encoder *e)
{
    free(e);
}

int sbc_encoder_encode(sbc_encoder *e, const int16_t *pcm, int frames,
                       unsigned char *out, size_t out_max)
{
    int16_t frame[MAX_FRAME_PCM_SAMPLES];
    size_t channels, bytes_per_frame, src_bytes, in_off = 0;
    size_t out_n = 0;

    if (!e || !pcm || frames < 0 || !out) return -1;
    channels = (size_t)bta_sbc_channels(&e->st);
    bytes_per_frame = channels * sizeof(int16_t);
    if ((size_t)frames > (size_t)-1 / bytes_per_frame) return -1;
    src_bytes = (size_t)frames * bytes_per_frame;

    while (1) {
        size_t off = 0;
        size_t space, rem, take;
        int n;

        while ((size_t)e->pending_bytes - off >= e->codesize &&
               out_n <= out_max && out_max - out_n >= e->framelen) {
            memcpy(frame, e->pcm_pending + off, e->codesize);
            n = bta_sbc_encode_frame(&e->st, frame, out + out_n,
                                     out_max - out_n);
            if (n <= 0) return -1;
            off += e->codesize;
            out_n += (size_t)n;
        }
        if (off) {
            memmove(e->pcm_pending, e->pcm_pending + off,
                    (size_t)e->pending_bytes - off);
            e->pending_bytes -= (int)off;
        }
        if (in_off >= src_bytes) break;
        rem = src_bytes - in_off;
        if (e->pending_bytes == 0 && rem >= e->codesize &&
            out_n <= out_max && out_max - out_n >= e->framelen) {
            memcpy(frame, (const unsigned char *)pcm + in_off, e->codesize);
            n = bta_sbc_encode_frame(&e->st, frame, out + out_n,
                                     out_max - out_n);
            if (n <= 0) return -1;
            in_off += e->codesize;
            out_n += (size_t)n;
            continue;
        }
        space = sizeof e->pcm_pending - (size_t)e->pending_bytes;
        if (space == 0) {
            memmove(e->pcm_pending, e->pcm_pending + e->codesize,
                    (size_t)e->pending_bytes - e->codesize);
            e->pending_bytes -= (int)e->codesize;
            continue;
        }
        take = rem < space ? rem : space;
        memcpy(e->pcm_pending + e->pending_bytes,
               (const unsigned char *)pcm + in_off, take);
        e->pending_bytes += (int)take;
        in_off += take;
    }
    return out_n > (size_t)INT_MAX ? -1 : (int)out_n;
}

int sbc_encoder_set_bitpool(sbc_encoder *e, int bitpool)
{
    if (!e) return -1;
    if (bitpool < e->bitpool_min) bitpool = e->bitpool_min;
    if (bitpool > e->bitpool_max) bitpool = e->bitpool_max;
    e->st.bitpool = bitpool;
    e->framelen = bta_sbc_frame_len(&e->st);
    return bitpool;
}

int sbc_encoder_bitpool(const sbc_encoder *e)
{
    return e ? e->st.bitpool : 0;
}

size_t sbc_encoder_frame_bytes(const sbc_encoder *e)
{
    return e ? e->framelen : 0;
}

size_t sbc_encoder_codesize(const sbc_encoder *e)
{
    return e ? e->codesize : 0;
}

int sbc_encoder_frame_samples(const sbc_encoder *e)
{
    return e ? e->samples_per_frame : 0;
}
