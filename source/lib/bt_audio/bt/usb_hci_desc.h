/* Bluetooth audio for AniketosHEN.
 * Ported from HearBridge-PS5 (https://github.com/X-F1REBALL-X/HearBridge-PS5),
 * Copyright (C) 2026 X-F1REBALL-X, licensed under GPL-3.0-or-later. */
#ifndef BT_AUDIO_USB_HCI_DESC_H
#define BT_AUDIO_USB_HCI_DESC_H

#include <stddef.h>
#include <stdint.h>

#define USBHCI_MAX_IFACES 4

struct usbhci_iface {
    int number;
    uint8_t evt_ep;
    uint8_t in_ep;
    uint8_t out_ep;
    uint16_t evt_mps;
    uint16_t in_mps;
    uint16_t out_mps;
    uint8_t spare_out_ep;
};

int usbhci_scan(const uint8_t *d, int len, struct usbhci_iface *found);
void usbhci_pair_out_with_in(struct usbhci_iface *f);
int usbhci_describe(const uint8_t *d, int len, char *out, size_t cap);

#endif
