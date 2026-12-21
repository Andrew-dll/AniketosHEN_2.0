/* Bluetooth audio for AniketosHEN.
 * Ported from HearBridge-PS5 (https://github.com/X-F1REBALL-X/HearBridge-PS5),
 * Copyright (C) 2026 X-F1REBALL-X, licensed under GPL-3.0-or-later. */
#ifndef BTA_DEVCLASS_H
#define BTA_DEVCLASS_H

#include <stdint.h>

const char *bta_dev_kind(uint32_t cod, const char *name);
int bta_dev_rank(uint32_t cod, const char *name);
int bta_dev_rank_class(uint32_t cod);
int bta_dev_name_hints_headphones(const char *name);

#endif
