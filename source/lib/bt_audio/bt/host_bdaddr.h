/* Bluetooth audio for AniketosHEN.
 * Ported from HearBridge-PS5 (https://github.com/X-F1REBALL-X/HearBridge-PS5),
 * Copyright (C) 2026 X-F1REBALL-X, licensed under GPL-3.0-or-later. */
#ifndef BT_AUDIO_HOST_BDADDR_H
#define BT_AUDIO_HOST_BDADDR_H

#include "bta_paths.h"
#include "hci.h"

#define BTA_HOST_BDADDR_PATH BTA_STATE_DIR "/host_bdaddr"

int bta_host_bdaddr_load(unsigned char out[6]);
int bta_host_bdaddr_save(const unsigned char addr[6]);
void bta_host_bdaddr_learn_console(hci_t hci);
int bta_host_bdaddr_sync_usb(hci_t hci, int is_csr, int is_realtek);

#endif
