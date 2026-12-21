/* Bluetooth audio for AniketosHEN.
 * Ported from HearBridge-PS5 (https://github.com/X-F1REBALL-X/HearBridge-PS5),
 * Copyright (C) 2026 X-F1REBALL-X, licensed under GPL-3.0-or-later. */
#include "crc32.h"

#define CRC32_REFLECTED_POLY 0xEDB88320u

uint32_t crc32_update(uint32_t crc, const void *buf, size_t n)
{
    const uint8_t *data = buf;

    crc = ~crc;
    while (n--) {
        unsigned int bit;
        crc ^= *data++;
        for (bit = 0; bit < 8; bit++)
            crc = (crc >> 1) ^ (CRC32_REFLECTED_POLY & (0u - (crc & 1u)));
    }
    return ~crc;
}

uint32_t crc32_ieee(const void *buf, size_t n)
{
    return crc32_update(0, buf, n);
}

void crc32_hid_output_trailer(uint8_t *report, int len)
{
    static const uint8_t hid_output_header = 0xA2;
    uint32_t crc;
    int i;

    if (len < 4)
        return;
    crc = crc32_update(0, &hid_output_header, 1);
    crc = crc32_update(crc, report, (size_t)(len - 4));
    for (i = 0; i < 4; i++)
        report[len - 4 + i] = (uint8_t)(crc >> (8 * i));
}
