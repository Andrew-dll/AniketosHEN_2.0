/* Bluetooth audio for AniketosHEN.
 * Ported from HearBridge-PS5 (https://github.com/X-F1REBALL-X/HearBridge-PS5),
 * Copyright (C) 2026 X-F1REBALL-X, licensed under GPL-3.0-or-later. */
#include "adapter_pref.h"

#include <stdio.h>
#include <string.h>
#include <unistd.h>

static char s_path_override[128];

static const char *adapter_path(void)
{
    return s_path_override[0] ? s_path_override : BTA_ADAPTER_PATH;
}

void bta_adapter_path_override(const char *path)
{
    if (!path || !path[0]) {
        s_path_override[0] = 0;
        return;
    }
    snprintf(s_path_override, sizeof s_path_override, "%s", path);
}

static char to_lower(char c)
{
    return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
}

static int lower_copy(char *dst, size_t cap, const char *src)
{
    size_t i = 0;

    if (cap == 0) return 0;
    while (src[i]) {
        if (i + 1 >= cap) {
            dst[0] = 0;
            return 0;
        }
        dst[i] = to_lower(src[i]);
        i++;
    }
    dst[i] = 0;
    return 1;
}

static int is_digit(char c)
{
    return c >= '0' && c <= '9';
}

static int valid_ugen_node(const char *p)
{
    int n;

    if (strncmp(p, "ugen", 4) != 0) return 0;
    n = 4;
    if (!is_digit(p[n])) return 0;
    while (is_digit(p[n])) n++;
    if (p[n] != '.') return 0;
    n++;
    if (!is_digit(p[n])) return 0;
    while (is_digit(p[n])) n++;
    return p[n] == 0;
}

int bta_adapter_selection(char *node, int cap)
{
    FILE *f;
    char line[64], word[32];
    int n = 0, i = 0;

    if (node && cap > 0) node[0] = 0;
    f = fopen(adapter_path(), "r");
    if (!f) return BTA_SEL_AUTO;
    if (!fgets(line, sizeof line, f)) line[0] = 0;
    fclose(f);
    line[strcspn(line, "\r\n")] = 0;
    while (line[n] == ' ' || line[n] == '\t') n++;
    while (line[n] && line[n] != ' ' && line[n] != '\t') {
        if (i >= (int)sizeof word - 1) return BTA_SEL_AUTO;
        word[i++] = to_lower(line[n++]);
    }
    word[i] = 0;
    if (!word[0] || !strcmp(word, "auto")) return BTA_SEL_AUTO;
    if (!strcmp(word, "internal") || !strcmp(word, "console")) return BTA_SEL_INTERNAL;
    if (!strcmp(word, "usb") || !strcmp(word, "external") || !strcmp(word, "adapter"))
        return BTA_SEL_USB;
    if (!strncmp(word, "/dev/ugen", 9) || !strncmp(word, "ugen", 4)) {
        const char *p = word[0] == '/' ? word + 5 : word;
        if (!valid_ugen_node(p)) return BTA_SEL_AUTO;
        if (node && cap > 0)
            snprintf(node, (size_t)cap, "/dev/%s", p);
        return BTA_SEL_NODE;
    }
    return BTA_SEL_AUTO;
}

void bta_adapter_pref_word(char *out, int cap)
{
    char node[40];
    int sel;

    if (!out || cap <= 0) return;
    out[0] = 0;
    if (cap < 2) return;
    sel = bta_adapter_selection(node, (int)sizeof node);
    if (sel == BTA_SEL_INTERNAL) snprintf(out, (size_t)cap, "internal");
    else if (sel == BTA_SEL_USB) snprintf(out, (size_t)cap, "usb");
    else if (sel == BTA_SEL_NODE) {
        const char *p = node;
        if (!strncmp(p, "/dev/", 5)) p += 5;
        snprintf(out, (size_t)cap, "%s", p);
    } else snprintf(out, (size_t)cap, "auto");
}

int bta_adapter_pref_set(const char *word)
{
    char norm[32], line[40];
    FILE *f;
    int i = 0;

    if (!word || !word[0]) return 0;
    while (word[i] == ' ' || word[i] == '\t') i++;
    if (!lower_copy(norm, sizeof norm, word + i)) return 0;
    if (!strcmp(norm, "auto") || !strcmp(norm, "internal") || !strcmp(norm, "console") ||
        !strcmp(norm, "usb") || !strcmp(norm, "external") || !strcmp(norm, "adapter")) {
        if (!strcmp(norm, "console")) snprintf(line, sizeof line, "internal\n");
        else if (!strcmp(norm, "external") || !strcmp(norm, "adapter"))
            snprintf(line, sizeof line, "usb\n");
        else snprintf(line, sizeof line, "%s\n", norm);
    } else if (!strncmp(norm, "/dev/ugen", 9) || !strncmp(norm, "ugen", 4)) {
        const char *p = norm[0] == '/' ? norm + 5 : norm;
        if (!valid_ugen_node(p)) return 0;
        snprintf(line, sizeof line, "%s\n", p);
    } else return 0;

    {
        char tmp[160], got[40], want[40];
        const char *path = adapter_path();
        snprintf(tmp, sizeof tmp, "%s.tmp", path);
        f = fopen(tmp, "w");
        if (!f) return 0;
        if (fputs(line, f) < 0) { fclose(f); unlink(tmp); return 0; }
        if (fclose(f) != 0) { unlink(tmp); return 0; }
        if (rename(tmp, path) != 0) { unlink(tmp); return 0; }
        snprintf(want, sizeof want, "%s", line);
        want[strcspn(want, "\r\n")] = 0;
        f = fopen(path, "r");
        if (!f) return 0;
        if (!fgets(got, sizeof got, f)) { fclose(f); return 0; }
        fclose(f);
        got[strcspn(got, "\r\n")] = 0;
        if (strcmp(got, want) != 0) return 0;
    }
    return 1;
}
