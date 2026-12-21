/* Bluetooth audio for AniketosHEN.
 * Ported from HearBridge-PS5 (https://github.com/X-F1REBALL-X/HearBridge-PS5),
 * Copyright (C) 2026 X-F1REBALL-X, licensed under GPL-3.0-or-later. */
#include "avcap2.h"
#include "creds.h"
#include "diag.h"
#include "util.h"

#include <ps5/kernel.h>

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define NID_LoadStartModule "wzvqT4UqKX8"

#define NID_Avcap2Initialize "svzPXluOz8U"
#define NID_Avcap2Terminate  "gojqghDU+1Y"
#define NID_Avcap2OpenAudio  "3nHpE7Dp5SE"
#define NID_Avcap2Close      "tR7gPe1i8hw"
#define NID_Avcap2Start      "8CGNCwBsItI"
#define NID_Avcap2Stop       "Z5dKK0xnQ8g"
#define NID_Avcap2ReadAudio  "WhsHggqdwcg"

#define AVCAP2_INVALID 0x81950001u
#define AVCAP2_EMPTY   0x81950002u
#define AVCAP2_OVERRUN 0x81950004u
#define AVCAP2_ENDED   0x81950008u

#define OPEN_PARAM_SIZE 0x38
#define META_SIZE       0x10
#define SAMPLE_RATE     48000
#define CHANNELS        2
#define READ_BYTES      0x2000

#define AUTHID_AVCAP2   0x4900000000000002ULL
#define AUTHID_FALLBACK 0x4801000000000013ULL

enum {
    AUTH_MODE_KEEP = 0,
    AUTH_MODE_AVCAP2 = 1,
    AUTH_MODE_FALLBACK = 2,
};

typedef int (*avcap2_load_fn)(const char *, size_t, const void *, uint32_t, void *, int *);
typedef int (*avcap2_init_fn)(void);
typedef int (*avcap2_term_fn)(void);
typedef int (*avcap2_open_fn)(int64_t *, void *, int);
typedef int (*avcap2_close_fn)(int64_t);
typedef int (*avcap2_start_fn)(int64_t);
typedef int (*avcap2_stop_fn)(int64_t);
typedef int (*avcap2_read_fn)(int64_t, void *, size_t, void *, int);

struct avcap2_session {
    avcap2_init_fn init;
    avcap2_term_fn terminate;
    avcap2_open_fn open;
    avcap2_close_fn close;
    avcap2_start_fn start;
    avcap2_stop_fn stop;
    avcap2_read_fn read;
    int64_t handle;
    int auth_mode;
    float *buf;
    int restart_count;
    long last_ok_ms;
    long last_restart_ms;
    int read_flag;
    int dead;
    int format_checked;
    int is_s16;
    int channels;
    long rate_start_ms;
    uint64_t rate_bytes;
    int rate_done;
    int initialized;
};

static int resolve_libkernel(uint32_t *out)
{
    static const char *const names[] = {
        "libkernel_web.sprx",
        "libkernel.sprx",
        "libkernel_sys.sprx",
    };
    int i;

    for (i = 0; i < (int)(sizeof names / sizeof names[0]); i++)
        if (kernel_dynlib_handle(-1, names[i], out) == 0 && *out)
            return 0;
    return -1;
}

static int load_sprx(avcap2_load_fn load_start, const char *basename)
{
    static const char *const roots[] = {
        "/system/common/lib/",
        "",
        "/system/priv/lib/",
        "/system_ex/common_ex/lib/",
        "/system_ex/priv_ex/lib/",
    };
    uint32_t handle = 0;
    char path[256] = "";
    int last_rv = 0;
    int last_res = -1;
    int i;

    if (kernel_dynlib_handle(-1, basename, &handle) == 0 && handle) {
        diag_set(basename, "already loaded (handle %#x)", handle);
        return 0;
    }
    if (!load_start) {
        diag_set(basename, "FAILED: sceKernelLoadStartModule not resolved");
        return -1;
    }
    for (i = 0; i < (int)(sizeof roots / sizeof roots[0]); i++) {
        int res = -1;
        int rv;

        snprintf(path, sizeof path, "%s%s", roots[i], basename);
        rv = load_start(path, 0, 0, 0, 0, &res);
        if (kernel_dynlib_handle(-1, basename, &handle) == 0 && handle) {
            diag_set(basename, "loaded from %s (rv %d, res %d, handle %#x)",
                     path, rv, res, handle);
            return 0;
        }
        last_rv = rv;
        last_res = res;
    }
    diag_set(basename, "FAILED to load (last try %s: rv %d res %d)",
             path, last_rv, last_res);
    return -1;
}

static void fill_open_param(unsigned char *param)
{
    uint64_t size = OPEN_PARAM_SIZE;
    uint64_t reserved = 0x18;
    uint32_t source = 2;
    uint32_t sentinel = 0xffffffffu;

    memset(param, 0, OPEN_PARAM_SIZE);
    memcpy(param + 0x00, &size, sizeof size);
    memcpy(param + 0x08, &reserved, sizeof reserved);
    memcpy(param + 0x14, &source, sizeof source);
    memcpy(param + 0x1c, &sentinel, sizeof sentinel);
}

static void fill_read_meta(unsigned char *meta)
{
    uint32_t size = META_SIZE;

    memset(meta, 0, META_SIZE);
    memcpy(meta, &size, sizeof size);
}

static int start_capture(avcap2_session *s, int auth_mode)
{
    unsigned char open_param[OPEN_PARAM_SIZE];
    int64_t handle = 0;
    int rv;

    rv = s->init();
    if (rv != 0) {
        diag_set("audio open", "auth_mode %d: sceAvcap2Initialize failed %#x", auth_mode, (unsigned)rv);
        return rv;
    }
    s->initialized = 1;
    fill_open_param(open_param);
    rv = s->open(&handle, open_param, 0);
    diag_set("audio open", "auth_mode %d: Initialize ok, OpenAudio rv %#x handle %#llx",
             auth_mode, (unsigned)rv, (unsigned long long)handle);
    if (rv != 0 || handle == 0) {
        if (s->terminate)
            s->terminate();
        s->initialized = 0;
        return rv != 0 ? rv : -1;
    }
    rv = s->start(handle);
    if (rv != 0) {
        diag_set("audio open", "auth_mode %d: Start failed %#x", auth_mode, (unsigned)rv);
        s->close(handle);
        if (s->terminate)
            s->terminate();
        s->initialized = 0;
        return rv;
    }
    s->handle = handle;
    return 0;
}

static int open_session(avcap2_session *s, int auth_mode)
{
    bta_creds saved;
    uint64_t authid;
    int rv;

    if (auth_mode == AUTH_MODE_KEEP)
        return start_capture(s, auth_mode);
    authid = auth_mode == AUTH_MODE_AVCAP2 ? AUTHID_AVCAP2 : AUTHID_FALLBACK;
    memset(&saved, 0, sizeof saved);
    (void)creds_elevate(authid, &saved, "avcap2");
    rv = start_capture(s, auth_mode);
    creds_restore(&saved, "avcap2");
    return rv;
}

static int session_restart(avcap2_session *s)
{
    if (s->handle) {
        s->stop(s->handle);
        s->close(s->handle);
        s->handle = 0;
    }
    if (s->initialized && s->terminate)
        s->terminate();
    s->initialized = 0;
    return open_session(s, s->auth_mode);
}

static void detect_sample_format(avcap2_session *s, int bytes)
{
    const uint32_t *words = (const uint32_t *)(const void *)s->buf;
    int count = bytes / 4;
    int bad = 0;
    int nonzero = 0;
    int i;

    for (i = 0; i < count; i++) {
        uint32_t word = words[i];
        uint32_t exponent;

        if (word == 0 || word == 0x80000000u)
            continue;
        nonzero++;
        exponent = (word >> 23) & 0xffu;
        if (exponent > 0x7fu || exponent < 0x50u)
            bad++;
    }
    if (nonzero >= 64) {
        s->format_checked = 1;
        s->is_s16 = bad * 4 > nonzero;
    }
}

static void detect_channel_count(avcap2_session *s, int bytes, long now)
{
    if (!s->rate_start_ms)
        s->rate_start_ms = now;
    s->rate_bytes += (uint64_t)bytes;
    if (now - s->rate_start_ms < 2000)
        return;

    {
        double bps = (double)s->rate_bytes * 1000.0 / (double)(now - s->rate_start_ms);
        double bytes_per_channel = (double)SAMPLE_RATE * (s->is_s16 ? 2.0 : 4.0);
        double channels = bps / bytes_per_channel;
        int rounded = (int)(channels + 0.5);
        double deviation = channels - (double)rounded;

        s->channels = ((rounded == 4 || rounded == 6 || rounded == 8) &&
                       deviation < 0.15 && deviation > -0.15) ? rounded : CHANNELS;
        s->rate_done = 1;
    }
}

static int convert_to_s16(avcap2_session *s, int16_t *out, int max_frames,
                          int bytes, float *peak_out)
{
    const int bytes_per_sample = s->is_s16 ? 2 : 4;
    const int channels = s->channels;
    const int16_t *samples = (const int16_t *)(const void *)s->buf;
    int frames = bytes / (channels * bytes_per_sample);
    float peak = 0.f;
    int f;

    if (frames > max_frames)
        frames = max_frames;
    for (f = 0; f < frames; f++) {
        int c;

        for (c = 0; c < CHANNELS; c++) {
            float v;
            float magnitude;

            if (s->is_s16)
                v = (float)samples[f * channels + c] / 32768.f;
            else
                v = s->buf[f * channels + c];
            if (!(v == v) || v > 1e30f || v < -1e30f)
                v = 0.f;
            if (v > 1.f)
                v = 1.f;
            if (v < -1.f)
                v = -1.f;
            magnitude = v < 0 ? -v : v;
            if (magnitude > peak)
                peak = magnitude;
            out[f * CHANNELS + c] = (int16_t)(int)(v * 32767.f);
        }
    }
    *peak_out = peak;
    return frames;
}

int avcap2_probe(void)
{
    static const char *const nids[] = {
        NID_Avcap2Initialize,
        NID_Avcap2OpenAudio,
        NID_Avcap2Start,
        NID_Avcap2ReadAudio,
        NID_Avcap2Stop,
        NID_Avcap2Close,
    };
    uint32_t kernel_handle = 0;
    uint32_t avcap2_handle = 0;
    avcap2_load_fn load_start;
    int missing = 0;
    int i;

    if (resolve_libkernel(&kernel_handle) != 0) {
        diag_set("audio libs", "FAILED: libkernel handle not found");
        return -1;
    }
    load_start = (avcap2_load_fn)kernel_dynlib_resolve(-1, kernel_handle, NID_LoadStartModule);
    if (load_sprx(load_start, "libSceIpmi.sprx") != 0 ||
        load_sprx(load_start, "libSceAvcap2.sprx") != 0) {
        diag_set("audio libs", "FAILED: see the libSce*.sprx lines");
        return -1;
    }
    if (kernel_dynlib_handle(-1, "libSceAvcap2.sprx", &avcap2_handle) != 0 || !avcap2_handle) {
        diag_set("audio libs", "FAILED: no libSceAvcap2 handle");
        return -1;
    }
    for (i = 0; i < (int)(sizeof nids / sizeof nids[0]); i++)
        if (!kernel_dynlib_resolve(-1, avcap2_handle, nids[i]))
            missing++;
    if (missing)
        diag_set("audio libs", "loaded, %d Avcap2 function(s) missing", missing);
    else
        diag_set("audio libs", "loaded, all Avcap2 functions resolved");
    return missing ? -1 : 0;
}

avcap2_session *avcap2_session_open(void)
{
    avcap2_session *s;
    uint32_t kernel_handle = 0;
    uint32_t avcap2_handle = 0;
    avcap2_load_fn load_start;
    int mode;
    int opened = 0;

    s = calloc(1, sizeof *s);
    if (!s)
        return NULL;
    if (resolve_libkernel(&kernel_handle) != 0) {
        free(s);
        return NULL;
    }
    load_start = (avcap2_load_fn)kernel_dynlib_resolve(-1, kernel_handle, NID_LoadStartModule);
    if (load_sprx(load_start, "libSceIpmi.sprx") != 0 ||
        load_sprx(load_start, "libSceAvcap2.sprx") != 0) {
        free(s);
        return NULL;
    }
    if (kernel_dynlib_handle(-1, "libSceAvcap2.sprx", &avcap2_handle) != 0 || !avcap2_handle) {
        free(s);
        return NULL;
    }
    s->init = (avcap2_init_fn)kernel_dynlib_resolve(-1, avcap2_handle, NID_Avcap2Initialize);
    s->terminate = (avcap2_term_fn)kernel_dynlib_resolve(-1, avcap2_handle, NID_Avcap2Terminate);
    s->open = (avcap2_open_fn)kernel_dynlib_resolve(-1, avcap2_handle, NID_Avcap2OpenAudio);
    s->close = (avcap2_close_fn)kernel_dynlib_resolve(-1, avcap2_handle, NID_Avcap2Close);
    s->start = (avcap2_start_fn)kernel_dynlib_resolve(-1, avcap2_handle, NID_Avcap2Start);
    s->stop = (avcap2_stop_fn)kernel_dynlib_resolve(-1, avcap2_handle, NID_Avcap2Stop);
    s->read = (avcap2_read_fn)kernel_dynlib_resolve(-1, avcap2_handle, NID_Avcap2ReadAudio);
    if (!s->init || !s->open || !s->start || !s->read || !s->stop || !s->close) {
        diag_set("audio session", "FAILED: Avcap2 functions missing");
        (void)diag_save();
        free(s);
        return NULL;
    }
    s->buf = (float *)malloc(READ_BYTES);
    if (!s->buf) {
        free(s);
        return NULL;
    }

    for (mode = AUTH_MODE_KEEP; mode <= AUTH_MODE_FALLBACK; mode++) {
        if (open_session(s, mode) == 0 && s->handle) {
            s->auth_mode = mode;
            opened = 1;
            break;
        }
        s->handle = 0;
    }
    if (!opened) {
        diag_set("audio session", "FAILED: Open/Start failed in every auth mode");
        (void)diag_save();
        free(s->buf);
        free(s);
        return NULL;
    }
    s->read_flag = 1;
    s->channels = CHANNELS;
    s->last_ok_ms = now_ms();
    s->last_restart_ms = s->last_ok_ms;
    usleep(100000);
    diag_set("audio session", "ok (auth_mode %d)", s->auth_mode);
    (void)diag_save();
    return s;
}

void avcap2_session_close(avcap2_session *s)
{
    if (!s)
        return;
    if (s->handle) {
        s->stop(s->handle);
        s->close(s->handle);
        s->handle = 0;
    }
    if (s->initialized && s->terminate)
        s->terminate();
    s->initialized = 0;
    free(s->buf);
    free(s);
}

int avcap2_session_read_s16(avcap2_session *s, int16_t *out, int max_frames,
                            float *peak_abs)
{
    unsigned char meta[META_SIZE];
    int got;
    long now;

    if (peak_abs)
        *peak_abs = 0.f;
    if (!s || !out || max_frames <= 0 || s->dead)
        return -1;
    fill_read_meta(meta);
    got = s->read(s->handle, s->buf, READ_BYTES, meta, s->read_flag);
    now = now_ms();
    if (got > 0) {
        int bytes = got > READ_BYTES ? READ_BYTES : got;
        float peak = 0.f;
        int frames;

        if (!s->format_checked)
            detect_sample_format(s, bytes);
        if (!s->rate_done)
            detect_channel_count(s, bytes, now);
        frames = convert_to_s16(s, out, max_frames, bytes, &peak);
        s->last_ok_ms = now;
        if (peak_abs)
            *peak_abs = peak;
        return frames;
    }
    if ((unsigned)got == AVCAP2_EMPTY || (unsigned)got == AVCAP2_OVERRUN)
        return 0;
    if ((unsigned)got == AVCAP2_ENDED) {
        s->dead = 1;
        return -1;
    }
    if ((unsigned)got == AVCAP2_INVALID) {
        if (now - s->last_ok_ms > 800 && now - s->last_restart_ms > 800 &&
            s->restart_count < 3) {
            s->restart_count++;
            s->last_restart_ms = now;
            if (s->restart_count == 2)
                s->read_flag = 0;
            if (session_restart(s) != 0) {
                s->dead = 1;
                return -1;
            }
            usleep(100000);
            s->last_ok_ms = now_ms();
        }
        return 0;
    }
    return 0;
}
