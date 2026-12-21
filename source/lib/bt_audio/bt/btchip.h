/* Bluetooth audio for AniketosHEN.
 * Ported from HearBridge-PS5 (https://github.com/X-F1REBALL-X/HearBridge-PS5),
 * Copyright (C) 2026 X-F1REBALL-X, licensed under GPL-3.0-or-later. */
#ifndef BT_AUDIO_BTCHIP_H
#define BT_AUDIO_BTCHIP_H

#define BTCHIP_VID_MARVELL   0x1286
#define BTCHIP_VID_MEDIATEK  0x0e8d
#define BTCHIP_VID_REALTEK   0x0bda
#define BTCHIP_VID_CSR       0x0a12
#define BTCHIP_VID_BROADCOM  0x0a5c
#define BTCHIP_VID_INTEL     0x8087

enum {
    BTCHIP_PROFILE_DEFAULT = 0,
    BTCHIP_PROFILE_MEDIATEK = 1
};

const char *btchip_vendor(int vid);
int btchip_is_mediatek(int vid);
int btchip_is_realtek(int vid);
int btchip_is_csr(int vid);
void btchip_describe(int vid, int pid, char *out, int cap);
int btchip_parse_override(const char *text);
int btchip_profile(int vid, int override);
const char *btchip_profile_name(int profile);
void btchip_set_override(int override);
int btchip_get_override(void);

#endif
