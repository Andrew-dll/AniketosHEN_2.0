/* Bluetooth audio for AniketosHEN.
 * Ported from HearBridge-PS5 (https://github.com/X-F1REBALL-X/HearBridge-PS5),
 * Copyright (C) 2026 X-F1REBALL-X, licensed under GPL-3.0-or-later. */
#ifndef BT_AUDIO_SYSINFO_H
#define BT_AUDIO_SYSINFO_H

void *sysinfo_libkernel_nid(const char *nid);
void sysinfo_collect(void);

#endif
