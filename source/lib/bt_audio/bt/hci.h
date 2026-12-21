/* Bluetooth audio for AniketosHEN.
 * Ported from HearBridge-PS5 (https://github.com/X-F1REBALL-X/HearBridge-PS5),
 * Copyright (C) 2026 X-F1REBALL-X, licensed under GPL-3.0-or-later. */
#ifndef BT_AUDIO_HCI_H
#define BT_AUDIO_HCI_H

#define HCI_PKT_MAX 1100

typedef struct hci_ops {
    int  (*next_acl)(void *self, unsigned char *dst, int cap);
    int  (*next_event)(void *self, unsigned char *dst, int cap);
    int  (*pump)(void *self, int wait_ms);
    int  (*cmd)(void *self, unsigned op, const void *args, int nargs);
    int  (*acl_send)(void *self, const unsigned char *frame, int nbytes);
    void (*diag)(void *self);
    void (*close)(void *self);
} hci_ops;

typedef struct {
    void          *ctx;
    const hci_ops *ops;
} hci_t;

#endif
