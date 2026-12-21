/* Bluetooth audio for AniketosHEN.
 * Ported from HearBridge-PS5 (https://github.com/X-F1REBALL-X/HearBridge-PS5),
 * Copyright (C) 2026 X-F1REBALL-X, licensed under GPL-3.0-or-later. */
#ifndef BTA_UTF8_H
#define BTA_UTF8_H

#include <stddef.h>

size_t bta_utf8_clean(char *s);
void bta_utf8_copy(char *dst, size_t cap, const char *src, size_t srclen);

#endif
