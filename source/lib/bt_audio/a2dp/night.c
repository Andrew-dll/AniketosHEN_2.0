/* Bluetooth audio for AniketosHEN.
 * Ported from HearBridge-PS5 (https://github.com/X-F1REBALL-X/HearBridge-PS5),
 * Copyright (C) 2026 X-F1REBALL-X, licensed under GPL-3.0-or-later. */
#include "night.h"

#include <stdint.h>
#include <string.h>

#define DB_PER_LOG2 6.0205999f

static float abs_f32(float x)
{
    return x < 0.f ? -x : x;
}

static float log2_approx(float x)
{
    union { float f; uint32_t i; } u = { x };
    float exponent = (float)(int)((u.i >> 23) & 255u) - 127.f;
    float mantissa;

    u.i = (u.i & 0x007FFFFFu) | 0x3F800000u;
    mantissa = u.f;
    return exponent + (((0.15824871f * mantissa - 1.05187502f) * mantissa
                        + 3.04788335f) * mantissa - 2.15468851f);
}

static float exp2_approx(float x)
{
    union { float f; uint32_t i; } u;
    int exponent;
    float fraction;

    if (x < -126.f) return 0.f;
    if (x > 126.f) x = 126.f;
    exponent = (int)x;
    if ((float)exponent > x) exponent--;
    fraction = x - (float)exponent;
    u.f = 1.f + fraction *
          (0.6951786f + fraction * (0.2261204f + fraction * 0.0787010f));
    u.i += (uint32_t)exponent << 23;
    return u.f;
}

static float smoothing_coef(float ms, int rate)
{
    return 1.f - exp2_approx(-1.4426950f * 1000.f / (ms * (float)rate));
}

void bta_night_init(bta_night *n, int rate)
{
    memset(n, 0, sizeof *n);
    if (rate <= 0) rate = 48000;
    n->a_env = smoothing_coef(2.f, rate);
    n->r_env = smoothing_coef(120.f, rate);
    n->a_g = smoothing_coef(4.f, rate);
    n->r_g = smoothing_coef(300.f, rate);
    n->gain = 1.f;
}

void bta_night_set(bta_night *n, int on)
{
    on = on != 0;
    if (on && !n->on) {
        n->env = 0.f;
        n->gain = 1.f;
    }
    n->on = on;
}

float bta_night_curve_db(float level_db)
{
    float gain_db = BTA_NIGHT_MAKEUP_DB;
    float fade_start = BTA_NIGHT_FLOOR_DB - 8.f;

    if (level_db > BTA_NIGHT_THRESH_DB)
        gain_db -= (level_db - BTA_NIGHT_THRESH_DB) * (1.f - 1.f / BTA_NIGHT_RATIO);
    if (level_db < BTA_NIGHT_FLOOR_DB) {
        float fade = level_db <= fade_start ? 0.f :
                     (level_db - fade_start) / (BTA_NIGHT_FLOOR_DB - fade_start);
        gain_db *= fade;
    }
    return gain_db;
}

static int16_t float_to_s16(float value)
{
    value *= 32767.f;
    value += value >= 0.f ? .5f : -.5f;
    if (value > 32767.f) return 32767;
    if (value < -32768.f) return -32768;
    return (int16_t)(int)value;
}

void bta_night_process(bta_night *n, int16_t *pcm, int frames)
{
    int i;

    if (!n->on) return;
    for (i = 0; i < frames; i++) {
        float left = pcm[2 * i] / 32768.f;
        float right = pcm[2 * i + 1] / 32768.f;
        float abs_left = abs_f32(left);
        float abs_right = abs_f32(right);
        float peak = abs_left > abs_right ? abs_left : abs_right;
        float level_db, target, out_left, out_right, abs_out_left, abs_out_right, out_peak;

        n->env += (peak > n->env ? n->a_env : n->r_env) * (peak - n->env);
        level_db = n->env > 1e-6f ? DB_PER_LOG2 * log2_approx(n->env) : -120.f;
        target = exp2_approx(bta_night_curve_db(level_db) / DB_PER_LOG2);
        n->gain += (target < n->gain ? n->a_g : n->r_g) * (target - n->gain);
        out_left = left * n->gain;
        out_right = right * n->gain;
        abs_out_left = abs_f32(out_left);
        abs_out_right = abs_f32(out_right);
        out_peak = abs_out_left > abs_out_right ? abs_out_left : abs_out_right;
        if (out_peak > BTA_NIGHT_CEIL) {
            float scale = BTA_NIGHT_CEIL / out_peak;
            out_left *= scale;
            out_right *= scale;
        }
        pcm[2 * i] = float_to_s16(out_left);
        pcm[2 * i + 1] = float_to_s16(out_right);
    }
}

int bta_night_gain_db10(const bta_night *n)
{
    float db10;

    if (!n->on || n->gain <= 0.f) return 0;
    db10 = 10.f * DB_PER_LOG2 * log2_approx(n->gain);
    return (int)(db10 + (db10 >= 0.f ? .5f : -.5f));
}
