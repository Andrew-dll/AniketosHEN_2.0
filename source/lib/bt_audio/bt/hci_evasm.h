/* Bluetooth audio for AniketosHEN.
 * Ported from HearBridge-PS5 (https://github.com/X-F1REBALL-X/HearBridge-PS5),
 * Copyright (C) 2026 X-F1REBALL-X, licensed under GPL-3.0-or-later. */
#ifndef BT_AUDIO_HCI_EVASM_H
#define BT_AUDIO_HCI_EVASM_H

#include <stdint.h>

#define HCI_EVASM_STALE_MS 100

struct hci_evasm {
    uint8_t  acc[2 + 255 + 64];
    int      fill;
    long     last_ms;
    unsigned abandoned;
};

typedef void (*hci_evasm_cb)(void *user, const uint8_t *evt, int len);

void hci_evasm_reset(struct hci_evasm *state);
void hci_evasm_push(struct hci_evasm *state, const uint8_t *chunk, int len,
                    long now, hci_evasm_cb on_event, void *user);

#endif
