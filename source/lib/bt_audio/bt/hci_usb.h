/* Bluetooth audio for AniketosHEN.
 * Ported from HearBridge-PS5 (https://github.com/X-F1REBALL-X/HearBridge-PS5),
 * Copyright (C) 2026 X-F1REBALL-X, licensed under GPL-3.0-or-later. */
#ifndef BT_AUDIO_HCI_USB_H
#define BT_AUDIO_HCI_USB_H

#include "hci.h"

int hci_usb_open(hci_t *out);
int hci_usb_is_external(void);
const char *hci_usb_node(void);
int hci_usb_chip(int *vid, int *pid);

extern void (*hci_usb_conn_req_hook)(hci_t hci, const unsigned char *ev, int n);

void hci_usb_yield(int ms);
void hci_usb_hint(int streaming, int connecting, int sticky);
int hci_usb_list_nodes(char names[][32], int max);

struct hci_usb_adapter {
    char path[32];
    char label[24];
    int vid, pid;
    int internal;
};

int hci_usb_list_adapters(struct hci_usb_adapter *out, int max);
int hci_usb_survey(void);

#endif
