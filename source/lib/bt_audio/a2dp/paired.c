/* Bluetooth audio for AniketosHEN.
 * Ported from HearBridge-PS5 (https://github.com/X-F1REBALL-X/HearBridge-PS5),
 * Copyright (C) 2026 X-F1REBALL-X, licensed under GPL-3.0-or-later. */
#include "paired.h"
#include "devclass.h"
#include "utf8.h"

#include <stdio.h>
#include <string.h>

void paired_addr_text(const unsigned char addr[6], char out[18])
{
    snprintf(out, 18, "%02X:%02X:%02X:%02X:%02X:%02X",
             addr[5], addr[4], addr[3], addr[2], addr[1], addr[0]);
}

static int parse_link_key(const char *text, unsigned char key[16])
{
    int i;

    if (strlen(text) != 32 ||
        strspn(text, "0123456789abcdefABCDEF") != 32) return 0;
    for (i = 0; i < 16; i++) {
        unsigned value;
        if (sscanf(text + 2 * i, "%2x", &value) != 1) return 0;
        key[i] = (unsigned char)value;
    }
    return 1;
}

static int append_device(headset_ini *list, int count, int max, headset_ini *cur)
{
    if (count < max && cur->have_addr && cur->ok) list[count++] = *cur;
    memset(cur, 0, sizeof *cur);
    return count;
}

int paired_load(const char *path, headset_ini *list, int max)
{
    FILE *f = fopen(path, "r");
    char line[256];
    headset_ini cur;
    int count = 0, in_device = 0;

    if (!f) return 0;
    memset(&cur, 0, sizeof cur);
    while (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = '\0';
        if (!strcmp(line, "[device]")) {
            if (in_device) count = append_device(list, count, max, &cur);
            in_device = 1;
        } else if (!in_device) {
            continue;
        } else if (!strncmp(line, "addr=", 5)) {
            cur.have_addr = headset_parse_addr(line + 5, cur.addr);
        } else if (!strncmp(line, "name=", 5)) {
            bta_utf8_copy(cur.name, sizeof cur.name, line + 5, strlen(line + 5));
        } else if (!strncmp(line, "cod=", 4)) {
            unsigned value = 0;
            if (sscanf(line + 4, "%x", &value) != 1) value = 0;
            cur.cod = value;
        } else if (!strncmp(line, "key_type=", 9)) {
            unsigned value = 0;
            if (sscanf(line + 9, "%u", &value) != 1) value = 0;
            cur.key_type = (unsigned char)value;
        } else if (!strncmp(line, "key=", 4)) {
            cur.ok = parse_link_key(line + 4, cur.link_key);
        }
    }
    if (in_device) count = append_device(list, count, max, &cur);
    fclose(f);
    return count;
}

int paired_save(const char *path, const headset_ini *list, int n)
{
    char tmp[256], addr_text[18];
    FILE *f;
    int i, j, ok = 1, len;

    len = snprintf(tmp, sizeof tmp, "%s.tmp", path);
    if (len < 0 || (size_t)len >= sizeof tmp) return 0;
    f = fopen(tmp, "w");
    if (!f) return 0;
    fprintf(f, "# Bluetooth audio paired headsets, newest first\n");
    for (i = 0; i < n; i++) {
        paired_addr_text(list[i].addr, addr_text);
        fprintf(f, "[device]\naddr=%s\nname=%s\ncod=%06x\nkey_type=%u\nkey=",
                addr_text, list[i].name, (unsigned)list[i].cod,
                (unsigned)list[i].key_type);
        for (j = 0; j < 16; j++) fprintf(f, "%02x", list[i].link_key[j]);
        fprintf(f, "\n");
    }
    if (ferror(f)) ok = 0;
    if (fclose(f)) ok = 0;
    if (!ok || rename(tmp, path)) {
        remove(tmp);
        return 0;
    }
    return 1;
}

int paired_find(const headset_ini *list, int n, const unsigned char addr[6])
{
    int i;

    for (i = 0; i < n; i++) {
        if (!memcmp(list[i].addr, addr, 6)) return i;
    }
    return -1;
}

int paired_drop(headset_ini *list, int *n, const unsigned char addr[6])
{
    int index = paired_find(list, *n, addr);

    if (index < 0) return 0;
    memmove(list + index, list + index + 1,
            (size_t)(*n - index - 1) * sizeof *list);
    (*n)--;
    return 1;
}

void paired_put(headset_ini *list, int *n, int max, const headset_ini *device)
{
    headset_ini copy = *device;

    if (max <= 0) return;
    paired_drop(list, n, copy.addr);
    if (*n < 0) *n = 0;
    if (*n >= max) *n = max - 1;
    if (*n > 0) memmove(list + 1, list, (size_t)*n * sizeof *list);
    list[0] = copy;
    (*n)++;
}

static int append_json_string(char *out, size_t cap, size_t *len, const char *text)
{
    size_t pos = *len;

    for (; *text; text++) {
        unsigned char c = (unsigned char)*text;
        if (c == '"' || c == '\\') {
            if (pos + 2 >= cap) return 0;
            out[pos++] = '\\';
            out[pos++] = (char)c;
        } else if (c < 0x20) {
            if (pos + 6 >= cap) return 0;
            pos += (size_t)snprintf(out + pos, cap - pos, "\\u%04x", c);
        } else {
            if (pos + 1 >= cap) return 0;
            out[pos++] = (char)c;
        }
    }
    *len = pos;
    return 1;
}

int paired_json(const headset_ini *list, int n, const unsigned char *current,
                char *out, size_t cap)
{
    size_t len;
    int i;
    int written;

    if (cap < 32) return -1;
    written = snprintf(out, cap, "{\"devices\":[");
    if (written < 0 || (size_t)written >= cap) return -1;
    len = (size_t)written;
    for (i = 0; i < n; i++) {
        const char *kind;
        char addr_text[18];

        paired_addr_text(list[i].addr, addr_text);
        kind = bta_dev_kind(list[i].cod, list[i].name);
        written = snprintf(out + len, cap - len, "%s{\"addr\":\"%s\",\"name\":\"",
                           i ? "," : "", addr_text);
        if (written < 0 || (size_t)written >= cap - len) return -1;
        len += (size_t)written;
        if (!append_json_string(out, cap, &len, list[i].name)) return -1;
        written = snprintf(out + len, cap - len, "\",\"kind\":\"%s\",\"current\":%d}",
                           kind ? kind : "audio",
                           current && !memcmp(current, list[i].addr, 6));
        if (written < 0 || (size_t)written >= cap - len) return -1;
        len += (size_t)written;
    }
    if (cap - len < 3) return -1;
    len += (size_t)snprintf(out + len, cap - len, "]}");
    return (int)len;
}
