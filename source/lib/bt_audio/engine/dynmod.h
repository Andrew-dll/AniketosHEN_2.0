/* Bluetooth audio for AniketosHEN.
 * Ported from HearBridge-PS5 (https://github.com/X-F1REBALL-X/HearBridge-PS5),
 * Copyright (C) 2026 X-F1REBALL-X, licensed under GPL-3.0-or-later. */
#ifndef BT_AUDIO_DYNMOD_H
#define BT_AUDIO_DYNMOD_H

#include <stdint.h>

uint32_t bta_mod_open(const char *basename, char *how, int how_max);
intptr_t bta_mod_scan(const char *nid, const char *name, uint32_t *handle_out, int *count_out);
intptr_t bta_mod_sym(uint32_t handle, const char *nid, const char *name);
intptr_t bta_kernel_sym(const char *nid, const char *name, uint32_t *handle_out);

#endif
