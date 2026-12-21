/* Bluetooth audio for AniketosHEN.
 * Ported from HearBridge-PS5 (https://github.com/X-F1REBALL-X/HearBridge-PS5),
 * Copyright (C) 2026 X-F1REBALL-X, licensed under GPL-3.0-or-later. */
#include "hsprefs.h"

#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

static const char *const codec_keys[BTA_CODEC_N] = { "auto", "sbc", "hq", "xq" };

const char *bta_codec_key(int codec)
{
    return codec >= 0 && codec < BTA_CODEC_N ? codec_keys[codec] : "auto";
}

int bta_codec_from_key(const char *s)
{
    int i;

    if (!s)
        return -1;
    for (i = 0; i < BTA_CODEC_N; i++) {
        if (!strcmp(s, codec_keys[i]))
            return i;
    }
    return -1;
}

void bta_prefs_default(bta_prefs *p)
{
    if (!p)
        return;
    memset(p, 0, sizeof *p);
    p->codec = BTA_CODEC_AUTO;
    p->latency_ms = BTA_LAT_DEFAULT_MS;
    p->gain_pct = -1;
    p->hs_vol = -1;
    p->lat_auto = -1;
}

int bta_prefs_lat_auto(const bta_prefs *p)
{
    if (!p)
        return 1;
    return p->lat_auto >= 0 ? p->lat_auto != 0 : p->latency_ms == BTA_LAT_DEFAULT_MS;
}

int bta_prefs_gain(const bta_prefs *p)
{
    return p && p->gain_user && p->gain_pct >= 0 ? p->gain_pct : BTA_PREFS_GAIN_DEFAULT;
}

int bta_prefs_hs_volume(const bta_prefs *p)
{
    return p && p->hs_vol >= 0 ? p->hs_vol : BTA_PREFS_HS_VOL_DEFAULT;
}

void bta_prefs_new_headset(bta_prefs *p)
{
    if (p)
        p->latency_ms = BTA_LAT_DEFAULT_MS;
}

static int clamp_int(int value, int low, int high)
{
    if (value < low)
        return low;
    if (value > high)
        return high;
    return value;
}

static long parse_signed_long(const char *s, const char **end)
{
    const char *p = s;
    long value = 0;
    int negative = 0;
    int has_digits = 0;

    if (*p == '-' || *p == '+')
        negative = *p++ == '-';

    while (*p >= '0' && *p <= '9') {
        if (value < 100000)
            value = value * 10 + (*p - '0');
        p++;
        has_digits = 1;
    }

    *end = has_digits ? p : s;
    return negative ? -value : value;
}

void bta_prefs_parse(bta_prefs *p, const char *text)
{
    char line[128];
    const char *cursor = text;

    if (!p)
        return;
    while (cursor && *cursor) {
        const char *newline = strchr(cursor, '\n');
        size_t len = newline ? (size_t)(newline - cursor) : strlen(cursor);
        char *value;

        if (len >= sizeof line)
            len = sizeof line - 1;
        memcpy(line, cursor, len);
        line[len] = 0;
        while (len && (line[len - 1] == '\r' || line[len - 1] == ' '))
            line[--len] = 0;
        cursor = newline ? newline + 1 : NULL;

        value = strchr(line, '=');
        if (!value || line[0] == '#')
            continue;
        *value++ = 0;

        if (!strcmp(line, "codec")) {
            int codec = bta_codec_from_key(value);
            if (codec >= 0)
                p->codec = codec;
        } else if (!strcmp(line, "auto_xq")) {
            p->auto_no_xq = !strcmp(value, "off");
        } else if (!strcmp(line, "latency_ms")) {
            const char *end;
            long ms = parse_signed_long(value, &end);
            if (end != value)
                p->latency_ms = clamp_int((int)ms, BTA_LAT_MIN_MS, BTA_LAT_MAX_MS);
        } else if (!strcmp(line, "lat_auto")) {
            p->lat_auto = !strcmp(value, "on");
        } else if (!strcmp(line, "lat_learned")) {
            const char *end;
            long ms = parse_signed_long(value, &end);
            if (end != value)
                p->lat_learned = ms <= 0 || ms > 250 ? 0 : clamp_int((int)ms, 60, 250);
        } else if (!strcmp(line, "eq")) {
            p->eq_on = !strcmp(value, "on");
        } else if (!strcmp(line, "night")) {
            p->night = !strcmp(value, "on");
        } else if (!strcmp(line, "held")) {
            char *colon = strchr(value, ':');
            if (colon) {
                const char *end;
                long bitpool;
                int codec;

                *colon++ = 0;
                codec = bta_codec_from_key(value);
                bitpool = parse_signed_long(colon, &end);
                if (codec >= BTA_CODEC_SBC && end != colon) {
                    p->held_codec = codec;
                    p->held_bp = clamp_int((int)bitpool, 2, 64);
                }
            }
        } else if (!strcmp(line, "gain")) {
            const char *end;
            long gain = parse_signed_long(value, &end);
            if (end != value)
                p->gain_pct = clamp_int((int)gain, 0, 500);
        } else if (!strcmp(line, "gain_user")) {
            p->gain_user = !strcmp(value, "1");
        } else if (!strcmp(line, "hs_vol")) {
            const char *end;
            long volume = parse_signed_long(value, &end);
            if (end != value)
                p->hs_vol = clamp_int((int)volume, 0, 127);
        } else if (!strcmp(line, "eq_db")) {
            const char *s = value;
            int i;
            for (i = 0; i < BTA_EQ_BANDS; i++) {
                const char *end;
                long db = parse_signed_long(s, &end);
                if (end == s)
                    break;
                p->eq_db[i] = clamp_int((int)db, -BTA_EQ_MAX_DB, BTA_EQ_MAX_DB);
                s = end;
                if (*s == ',')
                    s++;
            }
        }
    }
}

int bta_prefs_format(const bta_prefs *p, char *out, int max)
{
    int n;
    int i;

    if (!p || !out || max <= 0)
        return -1;
    n = snprintf(out, (size_t)max,
                 "codec=%s\nauto_xq=%s\nlatency_ms=%d\neq=%s\neq_db=",
                 bta_codec_key(p->codec), p->auto_no_xq ? "off" : "on",
                 p->latency_ms, p->eq_on ? "on" : "off");

    for (i = 0; i < BTA_EQ_BANDS && n > 0 && n < max; i++)
        n += snprintf(out + n, (size_t)(max - n), "%s%d", i ? "," : "", p->eq_db[i]);
    if (n > 0 && n < max)
        n += snprintf(out + n, (size_t)(max - n), "\n");
    if (p->gain_user && p->gain_pct >= 0 && n > 0 && n < max)
        n += snprintf(out + n, (size_t)(max - n), "gain=%d\ngain_user=1\n", p->gain_pct);
    if (p->night && n > 0 && n < max)
        n += snprintf(out + n, (size_t)(max - n), "night=on\n");
    if (p->hs_vol >= 0 && n > 0 && n < max)
        n += snprintf(out + n, (size_t)(max - n), "hs_vol=%d\n", p->hs_vol);
    if (p->lat_auto >= 0 && n > 0 && n < max)
        n += snprintf(out + n, (size_t)(max - n), "lat_auto=%s\n", p->lat_auto ? "on" : "off");
    if (p->lat_learned > 0 && n > 0 && n < max)
        n += snprintf(out + n, (size_t)(max - n), "lat_learned=%d\n", p->lat_learned);
    if (p->held_codec >= BTA_CODEC_SBC && p->held_bp > 0 && n > 0 && n < max)
        n += snprintf(out + n, (size_t)(max - n), "held=%s:%d\n",
                      bta_codec_key(p->held_codec), p->held_bp);
    return n >= 0 && n < max ? n : -1;
}

void bta_prefs_path(const char *dir, const unsigned char addr[6], char *out, int max)
{
    if (!out || max <= 0)
        return;
    if (!dir || !addr) {
        out[0] = 0;
        return;
    }
    snprintf(out, (size_t)max, "%s/%02X%02X%02X%02X%02X%02X.txt", dir,
             addr[5], addr[4], addr[3], addr[2], addr[1], addr[0]);
}

int bta_prefs_load(const char *dir, const unsigned char addr[6], bta_prefs *p)
{
    char path[160];
    char buf[512];
    size_t n;
    int read_error;
    FILE *f;

    if (!dir || !addr || !p)
        return 0;
    bta_prefs_path(dir, addr, path, (int)sizeof path);
    f = fopen(path, "r");
    if (!f)
        return 0;
    n = fread(buf, 1, sizeof buf - 1, f);
    read_error = ferror(f);
    fclose(f);
    if (read_error)
        return 0;
    buf[n] = 0;
    bta_prefs_parse(p, buf);
    return 1;
}

int bta_prefs_save(const char *dir, const unsigned char addr[6], const bta_prefs *p)
{
    char path[160];
    char tmp[168];
    char buf[512];
    int n;
    size_t written;
    int close_error;
    FILE *f;

    if (!dir || !addr || !p)
        return 0;
    n = bta_prefs_format(p, buf, (int)sizeof buf);
    if (n <= 0)
        return 0;
    mkdir(dir, 0755);
    bta_prefs_path(dir, addr, path, (int)sizeof path);
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    f = fopen(tmp, "w");
    if (!f)
        return 0;
    written = fwrite(buf, 1, (size_t)n, f);
    close_error = fclose(f);
    if (written != (size_t)n || close_error != 0) {
        remove(tmp);
        return 0;
    }
    if (rename(tmp, path) != 0) {
        remove(tmp);
        return 0;
    }
    return 1;
}
