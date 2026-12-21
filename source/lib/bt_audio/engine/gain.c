/* Bluetooth audio for AniketosHEN.
 * Ported from HearBridge-PS5 (https://github.com/X-F1REBALL-X/HearBridge-PS5),
 * Copyright (C) 2026 X-F1REBALL-X, licensed under GPL-3.0-or-later. */
#include "gain.h"
#include "ctl.h"
#include "eq.h"

#include <stdio.h>

#define LIM_REL  0.99979167f
#define LIM_HOLD 480

static float s_env = 1.f;
static int s_hold;

int gain_parse_pct(const char *p)
{
    long whole = 0;
    long frac = 0;
    long frac_div = 1;
    int has_digits = 0;

    if (!p)
        return -1;
    while (*p == ' ' || *p == '\t')
        p++;
    for (; *p >= '0' && *p <= '9'; p++) {
        whole = whole * 10 + (*p - '0');
        has_digits = 1;
        if (whole > 1000)
            return BTA_GAIN_MAX_PCT;
    }
    if (*p == '.') {
        for (p++; *p >= '0' && *p <= '9' && frac_div < 1000; p++) {
            frac = frac * 10 + (*p - '0');
            frac_div *= 10;
            has_digits = 1;
        }
    }
    if (!has_digits)
        return -1;
    {
        long pct = whole * 100 + (frac * 100 + frac_div / 2) / frac_div;
        if (pct > BTA_GAIN_MAX_PCT)
            pct = BTA_GAIN_MAX_PCT;
        return (int)pct;
    }
}

void gain_format(int pct, char *out, int max)
{
    snprintf(out, (size_t)max, "%d.%02d\n", pct / 100, pct % 100);
}

void gain_limiter_reset(void)
{
    s_env = 1.f;
    s_hold = 0;
}

static float knee_gain(float a)
{
    const float t = BTA_LIMIT_KNEE;
    const float r = 1.f - BTA_LIMIT_KNEE;
    float u;

    if (a <= t)
        return 1.f;
    u = (a - t) / r;
    return (t + r * (u / (1.f + u))) / a;
}

static void limit_frame(float *left, float *right, float *peak)
{
    float al = *left < 0 ? -*left : *left;
    float ar = right ? (*right < 0 ? -*right : *right) : 0.f;
    float a = al > ar ? al : ar;
    float want = knee_gain(a);
    float out;

    if (want < s_env) {
        s_env = want;
        s_hold = LIM_HOLD;
    } else if (want < 1.f && want <= s_env * 1.02f) {
        s_hold = LIM_HOLD;
    } else if (s_hold > 0) {
        s_hold--;
    } else {
        s_env = 1.f - (1.f - s_env) * LIM_REL;
        if (want < s_env)
            s_env = want;
    }
    *left *= s_env;
    if (right)
        *right *= s_env;
    out = a * s_env;
    if (out > *peak)
        *peak = out;
}

static int16_t to16(float y)
{
    float v = y * 32767.f;

    if (v > 32767.f)
        v = 32767.f;
    if (v < -32767.f)
        v = -32767.f;
    return (int16_t)v;
}

int gain_apply_soft(int16_t *pcm, int samples, int gain_milli)
{
    float scale = (float)gain_milli / 1000.f / 32768.f;
    float peak = 0.f;
    int i;

    for (i = 0; i + 1 < samples; i += 2) {
        float left = (float)pcm[i] * scale;
        float right = (float)pcm[i + 1] * scale;

        limit_frame(&left, &right, &peak);
        pcm[i] = to16(left);
        pcm[i + 1] = to16(right);
    }
    if (i < samples) {
        float left = (float)pcm[i] * scale;

        limit_frame(&left, NULL, &peak);
        pcm[i] = to16(left);
    }
    return (int)(peak * 1000.f + 0.5f);
}

int gain_apply_soft_eq(int16_t *pcm, int samples, int gain_milli, void *eqp)
{
    bta_eq *eq = (bta_eq *)eqp;
    float buf[2048];
    float peak = 0.f;
    float gain;
    int off = 0;
    int i;
    int band;
    float z[BTA_EQ_NB][2];

    if (!eq || !eq->on)
        return gain_apply_soft(pcm, samples, gain_milli);
    gain = (float)gain_milli / 1000.f;
    while (off < samples) {
        int n = samples - off;

        if (n > (int)(sizeof buf / sizeof buf[0]))
            n = (int)(sizeof buf / sizeof buf[0]);
        n &= ~1;
        if (n <= 0)
            break;
        for (i = 0; i < n; i++)
            buf[i] = (float)pcm[off + i] / 32768.f;
        bta_eq_process(eq, buf, n / 2);
        for (i = 0; i < n; i += 2) {
            float left = buf[i] * gain;
            float right = buf[i + 1] * gain;

            limit_frame(&left, &right, &peak);
            pcm[off + i] = to16(left);
            pcm[off + i + 1] = to16(right);
        }
        off += n;
    }
    if (off < samples) {
        for (band = 0; band < BTA_EQ_NB; band++) {
            z[band][0] = eq->z[band][1][0];
            z[band][1] = eq->z[band][1][1];
        }
        buf[0] = (float)pcm[off] / 32768.f;
        buf[1] = 0.f;
        bta_eq_process(eq, buf, 1);
        for (band = 0; band < BTA_EQ_NB; band++) {
            eq->z[band][1][0] = z[band][0];
            eq->z[band][1][1] = z[band][1];
        }
        buf[0] *= gain;
        limit_frame(&buf[0], NULL, &peak);
        pcm[off] = to16(buf[0]);
    }
    return (int)(peak * 1000.f + 0.5f);
}
