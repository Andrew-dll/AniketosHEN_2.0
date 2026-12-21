/* Bluetooth audio for AniketosHEN.
 * Ported from HearBridge-PS5 (https://github.com/X-F1REBALL-X/HearBridge-PS5),
 * Copyright (C) 2026 X-F1REBALL-X, licensed under GPL-3.0-or-later. */
#include "eq.h"

#include <string.h>

#define PI 3.14159265358979323846

const int bta_eq_hz[BTA_EQ_NB] = { 80, 250, 1000, 3500, 10000 };
static const float band_q[BTA_EQ_NB] = { 0.707f, 1.0f, 1.0f, 1.0f, 0.707f };

double bta_sin(double x)
{
    double x_sq;
    double result;
    int negative = 0;

    x -= (double)(long)(x / (2 * PI)) * (2 * PI);
    if (x > PI) {
        x -= 2 * PI;
    }
    if (x < -PI) {
        x += 2 * PI;
    }
    if (x < 0) {
        x = -x;
        negative = 1;
    }
    if (x > PI / 2) {
        x = PI - x;
    }
    x_sq = x * x;
    result = x * (1 - x_sq / 6 * (1 - x_sq / 20 * (1 - x_sq / 42 * (1 - x_sq / 72 * (1 - x_sq / 110 * (1 - x_sq / 156))))));
    return negative ? -result : result;
}

double bta_cos(double x)
{
    return bta_sin(x + PI / 2);
}

static double bta_exp(double x)
{
    const double ln2 = 0.69314718055994530942;
    long exponent = (long)(x / ln2 + (x < 0 ? -0.5 : 0.5));
    double remainder = x - (double)exponent * ln2;
    double term = 1;
    double sum = 1;
    int i;

    for (i = 1; i < 14; i++) {
        term *= remainder / i;
        sum += term;
    }
    while (exponent > 0) {
        sum *= 2;
        exponent--;
    }
    while (exponent < 0) {
        sum *= 0.5;
        exponent++;
    }
    return sum;
}

double bta_pow10(double x)
{
    return bta_exp(x * 2.30258509299404568402);
}

double bta_sqrt(double x)
{
    double guess;
    int i;

    if (x <= 0) {
        return 0;
    }
    guess = x > 1 ? x : 1;
    for (i = 0; i < 40; i++) {
        guess = 0.5 * (guess + x / guess);
    }
    return guess;
}

double bta_log10(double x)
{
    double y, y2, sum = 0, term;
    int k = 0, i;

    if (x <= 0) {
        return -300;
    }
    while (x > 2) {
        x *= 0.5;
        k++;
    }
    while (x < 0.5) {
        x *= 2;
        k--;
    }
    y = (x - 1) / (x + 1);
    y2 = y * y;
    term = y;
    for (i = 1; i < 40; i += 2) {
        sum += term / i;
        term *= y2;
    }
    return (2 * sum + k * 0.69314718055994530942) / 2.30258509299404568402;
}

void bta_eq_init(bta_eq *e)
{
    memset(e, 0, sizeof *e);
}

static void design_biquad(bta_biquad *bq, int band, double gain_db, double sample_rate)
{
    double amp = bta_pow10(gain_db / 40.0);
    double w0 = 2 * PI * bta_eq_hz[band] / sample_rate;
    double cos_w0 = bta_cos(w0);
    double sin_w0 = bta_sin(w0);
    double alpha;
    double b0, b1, b2, a0, a1, a2;

    if (band == 0 || band == BTA_EQ_NB - 1) {
        double shelf_alpha = 2 * bta_sqrt(amp) * (sin_w0 / (2 * band_q[band]));
        if (band == 0) {
            b0 = amp * ((amp + 1) - (amp - 1) * cos_w0 + shelf_alpha);
            b1 = 2 * amp * ((amp - 1) - (amp + 1) * cos_w0);
            b2 = amp * ((amp + 1) - (amp - 1) * cos_w0 - shelf_alpha);
            a0 = (amp + 1) + (amp - 1) * cos_w0 + shelf_alpha;
            a1 = -2 * ((amp - 1) + (amp + 1) * cos_w0);
            a2 = (amp + 1) + (amp - 1) * cos_w0 - shelf_alpha;
        } else {
            b0 = amp * ((amp + 1) + (amp - 1) * cos_w0 + shelf_alpha);
            b1 = -2 * amp * ((amp - 1) + (amp + 1) * cos_w0);
            b2 = amp * ((amp + 1) + (amp - 1) * cos_w0 - shelf_alpha);
            a0 = (amp + 1) - (amp - 1) * cos_w0 + shelf_alpha;
            a1 = 2 * ((amp - 1) - (amp + 1) * cos_w0);
            a2 = (amp + 1) - (amp - 1) * cos_w0 - shelf_alpha;
        }
    } else {
        alpha = sin_w0 / (2 * band_q[band]);
        b0 = 1 + alpha * amp;
        b1 = -2 * cos_w0;
        b2 = 1 - alpha * amp;
        a0 = 1 + alpha / amp;
        a1 = -2 * cos_w0;
        a2 = 1 - alpha / amp;
    }
    bq->b0 = (float)(b0 / a0);
    bq->b1 = (float)(b1 / a0);
    bq->b2 = (float)(b2 / a0);
    bq->a1 = (float)(a1 / a0);
    bq->a2 = (float)(a2 / a0);
}

void bta_eq_set(bta_eq *e, int on, const int db[BTA_EQ_NB], int sample_rate)
{
    int rate = sample_rate > 0 ? sample_rate : 48000;
    int any = 0;
    int i;

    for (i = 0; i < BTA_EQ_NB; i++) {
        int d = db[i] < -12 ? -12 : db[i] > 12 ? 12 : db[i];
        e->db[i] = d;
        e->active[i] = on && d != 0;
        if (e->active[i]) {
            any = 1;
            design_biquad(&e->bq[i], i, d, rate);
        } else {
            memset(e->z[i], 0, sizeof e->z[i]);
        }
    }
    e->on = on && any;
}

void bta_eq_process(bta_eq *e, float *lr, int frames)
{
    int band;
    int channel;

    if (!e->on) {
        return;
    }
    for (band = 0; band < BTA_EQ_NB; band++) {
        const bta_biquad bq = e->bq[band];
        if (!e->active[band]) {
            continue;
        }
        for (channel = 0; channel < 2; channel++) {
            float z1 = e->z[band][channel][0];
            float z2 = e->z[band][channel][1];
            float *sample = lr + channel;
            int frame;

            for (frame = 0; frame < frames; frame++, sample += 2) {
                float x = *sample;
                float y = bq.b0 * x + z1;
                z1 = bq.b1 * x - bq.a1 * y + z2;
                z2 = bq.b2 * x - bq.a2 * y;
                *sample = y;
            }
            if (z1 < 1e-20f && z1 > -1e-20f) {
                z1 = 0;
            }
            if (z2 < 1e-20f && z2 > -1e-20f) {
                z2 = 0;
            }
            e->z[band][channel][0] = z1;
            e->z[band][channel][1] = z2;
        }
    }
}

float bta_eq_response_db(const bta_eq *e, float hz, int sample_rate)
{
    int rate = sample_rate > 0 ? sample_rate : 48000;
    double w;
    double cos_w;
    double sin_w;
    double cos_2w;
    double sin_2w;
    double total = 0;
    int band;

    if (!e->on) {
        return 0.f;
    }
    w = 2 * PI * hz / rate;
    cos_w = bta_cos(w);
    sin_w = bta_sin(w);
    cos_2w = bta_cos(2 * w);
    sin_2w = bta_sin(2 * w);
    for (band = 0; band < BTA_EQ_NB; band++) {
        const bta_biquad *bq = &e->bq[band];
        double nr, ni, dr, di;

        if (!e->active[band]) {
            continue;
        }
        nr = bq->b0 + bq->b1 * cos_w + bq->b2 * cos_2w;
        ni = -(bq->b1 * sin_w + bq->b2 * sin_2w);
        dr = 1 + bq->a1 * cos_w + bq->a2 * cos_2w;
        di = -(bq->a1 * sin_w + bq->a2 * sin_2w);
        total += 10 * bta_log10((nr * nr + ni * ni) / (dr * dr + di * di));
    }
    return (float)total;
}
