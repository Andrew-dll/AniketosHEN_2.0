/* Bluetooth audio for AniketosHEN.
 * Ported from HearBridge-PS5 (https://github.com/X-F1REBALL-X/HearBridge-PS5),
 * Copyright (C) 2026 X-F1REBALL-X, licensed under GPL-3.0-or-later. */
#include "utf8.h"

#include <string.h>

static int utf8_sequence_length(const unsigned char *p, size_t available)
{
    unsigned lead = p[0];
    unsigned needed;
    unsigned codepoint;
    unsigned minimum;
    unsigned i;

    if (lead < 0x80)
        return 1;
    if (lead >= 0xC2 && lead <= 0xDF) {
        needed = 1;
        codepoint = lead & 0x1F;
        minimum = 0x80;
    } else if (lead >= 0xE0 && lead <= 0xEF) {
        needed = 2;
        codepoint = lead & 0x0F;
        minimum = 0x800;
    } else if (lead >= 0xF0 && lead <= 0xF4) {
        needed = 3;
        codepoint = lead & 0x07;
        minimum = 0x10000;
    } else {
        return 0;
    }

    for (i = 1; i <= needed; i++) {
        if (i >= available)
            return -1;
        if ((p[i] & 0xC0) != 0x80)
            return 0;
        codepoint = (codepoint << 6) | (p[i] & 0x3F);
    }

    if (codepoint < minimum || codepoint > 0x10FFFF ||
        (codepoint >= 0xD800 && codepoint <= 0xDFFF))
        return 0;
    return (int)needed + 1;
}

size_t bta_utf8_clean(char *s)
{
    unsigned char *read = (unsigned char *)s;
    unsigned char *write = read;
    const unsigned char *end = read + strlen(s);

    while (read < end) {
        int length = utf8_sequence_length(read, (size_t)(end - read));

        if (length < 0)
            break;
        if (length == 0) {
            *write++ = '?';
            read++;
            continue;
        }
        if (length == 1 && (*read < 0x20 || *read == 0x7F)) {
            *write++ = ' ';
            read++;
            continue;
        }
        memmove(write, read, (size_t)length);
        write += length;
        read += length;
    }
    while (write > (unsigned char *)s && write[-1] == ' ')
        write--;
    *write = 0;
    return (size_t)(write - (unsigned char *)s);
}

void bta_utf8_copy(char *dst, size_t cap, const char *src, size_t srclen)
{
    size_t length = 0;

    if (cap == 0)
        return;
    while (length < srclen && src[length] != '\0')
        length++;
    if (length >= cap)
        length = cap - 1;
    memcpy(dst, src, length);
    dst[length] = '\0';
    bta_utf8_clean(dst);
}
