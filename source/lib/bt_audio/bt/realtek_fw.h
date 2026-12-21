/* Bluetooth audio for AniketosHEN.
 * Ported from HearBridge-PS5 (https://github.com/X-F1REBALL-X/HearBridge-PS5),
 * Copyright (C) 2026 X-F1REBALL-X, licensed under GPL-3.0-or-later. */
#ifndef BT_AUDIO_REALTEK_FW_H
#define BT_AUDIO_REALTEK_FW_H

#include "bta_paths.h"
#include <stddef.h>

#include "hci.h"

#define BTA_RTL_FW_DIR BTA_STATE_DIR "/firmware"

typedef struct {
    unsigned char  hci_version;
    unsigned short hci_revision;
    unsigned char  lmp_version;
    unsigned short manufacturer;
    unsigned short lmp_subversion;
} bta_chip_identity;

int bta_chip_identity_from_cc(const unsigned char *ev, int len, bta_chip_identity *out);

typedef struct {
    unsigned short lmp_subversion;
    unsigned short hci_revision;
    unsigned char  hci_version;
    const char    *name;
    const char    *firmware_file;
    const char    *config_file;
    int            config_required;
    const char    *firmware_file_v2;
} bta_rtl_chip;

typedef struct {
    unsigned short lmp_subversion;
    unsigned char  rom_version;
    unsigned char  key_id;
} bta_rtl_target;

const bta_rtl_chip *bta_rtl_chip_for(const bta_chip_identity *id);

int bta_rtl_in_rom_mode(const bta_chip_identity *id);

int bta_rtl_build_image(const unsigned char *fw, size_t fw_len,
                       const unsigned char *cfg, size_t cfg_len,
                       const bta_rtl_target *target,
                       unsigned char **out, size_t *out_len,
                       char *why, int why_cap);

int bta_rtl_upload(hci_t hci, const unsigned char *image, size_t image_len,
                  char *why, int why_cap);

int bta_rtl_ensure_firmware_dir(const char *dir);

int bta_rtl_ensure_firmware(void);

int bta_rtl_prepare(hci_t hci, char *why, int why_cap);

void bta_rtl_bdaddr_override(const unsigned char addr[6]);

int bta_rtl_repatch_bdaddr(hci_t hci, const unsigned char addr[6]);

#endif
