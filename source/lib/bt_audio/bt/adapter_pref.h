/* Bluetooth audio for AniketosHEN.
 * Ported from HearBridge-PS5 (https://github.com/X-F1REBALL-X/HearBridge-PS5),
 * Copyright (C) 2026 X-F1REBALL-X, licensed under GPL-3.0-or-later. */
#ifndef BT_AUDIO_ADAPTER_PREF_H
#define BT_AUDIO_ADAPTER_PREF_H

#include "bta_paths.h"

#define BTA_ADAPTER_PATH BTA_STATE_DIR "/adapter"

enum {
    BTA_SEL_AUTO = 0,
    BTA_SEL_INTERNAL,
    BTA_SEL_USB,
    BTA_SEL_NODE
};

int bta_adapter_selection(char *node, int cap);
void bta_adapter_pref_word(char *out, int cap);
int bta_adapter_pref_set(const char *word);
void bta_adapter_path_override(const char *path);

#endif
