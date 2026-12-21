/* Bluetooth audio for AniketosHEN.
 * Ported from HearBridge-PS5 (https://github.com/X-F1REBALL-X/HearBridge-PS5),
 * Copyright (C) 2026 X-F1REBALL-X, licensed under GPL-3.0-or-later. */
#include "headset_ini.h"
#include "hci_cmd.h"
#include "utf8.h"

#include <stdio.h>
#include <string.h>

static int hex_nibble(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

int headset_parse_addr(const char *s, unsigned char out[6])
{
    unsigned char bytes[6];
    int i;

    if (!s || strlen(s) != 17) return 0;
    for (i = 0; i < 6; i++) {
        int hi = hex_nibble(s[i * 3]);
        int lo = hex_nibble(s[i * 3 + 1]);
        if (hi < 0 || lo < 0) return 0;
        if (i < 5 && s[i * 3 + 2] != ':') return 0;
        bytes[i] = (unsigned char)((hi << 4) | lo);
    }
    for (i = 0; i < 6; i++) out[i] = bytes[5 - i];
    return 1;
}

static int parse_key(const char *s, unsigned char out[16])
{
    unsigned char key[16];
    int i;

    if (strlen(s) != 32) return 0;
    for (i = 0; i < 16; i++) {
        int hi = hex_nibble(s[i * 2]);
        int lo = hex_nibble(s[i * 2 + 1]);
        if (hi < 0 || lo < 0) return 0;
        key[i] = (unsigned char)((hi << 4) | lo);
    }
    memcpy(out, key, sizeof key);
    return 1;
}

int headset_ini_load(headset_ini *out)
{
    FILE *f;
    char line[256];

    if (!out) return 0;
    memset(out, 0, sizeof *out);
    f = fopen(HEADSET_INI_PATH, "r");
    if (!f) return 0;
    while (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = '\0';
        if (!strncmp(line, "addr=", 5)) {
            if (headset_parse_addr(line + 5, out->addr)) out->have_addr = 1;
        } else if (!strncmp(line, "name=", 5)) {
            bta_utf8_copy(out->name, sizeof out->name, line + 5, strlen(line + 5));
        } else if (!strncmp(line, "cod=", 4)) {
            unsigned cod;
            if (sscanf(line + 4, "%x", &cod) == 1) out->cod = cod;
        } else if (!strncmp(line, "key_type=", 9)) {
            unsigned type;
            if (sscanf(line + 9, "%u", &type) == 1)
                out->key_type = (unsigned char)type;
        } else if (!strncmp(line, "key=", 4)) {
            if (parse_key(line + 4, out->link_key)) out->ok = 1;
        }
    }
    fclose(f);
    if (!out->have_addr) out->ok = 0;
    return out->ok;
}

int headset_ini_save(const headset_ini *in)
{
    FILE *f;
    char addr[18];
    int ok = 1;
    int i;

    if (!in || !in->ok) return 0;
    f = fopen(HEADSET_INI_PATH, "w");
    if (!f) return 0;
    hci_addr_str(in->addr, addr);
    if (fprintf(f, "addr=%s\n", addr) < 0) ok = 0;
    if (fprintf(f, "name=%s\n", in->name) < 0) ok = 0;
    if (fprintf(f, "cod=%06x\n", (unsigned)in->cod) < 0) ok = 0;
    if (fprintf(f, "key_type=%u\n", (unsigned)in->key_type) < 0) ok = 0;
    if (fprintf(f, "key=") < 0) ok = 0;
    for (i = 0; i < 16; i++) {
        if (fprintf(f, "%02x", (unsigned)in->link_key[i]) < 0) ok = 0;
    }
    if (fprintf(f, "\n") < 0) ok = 0;
    if (fclose(f) != 0) ok = 0;
    return ok;
}
