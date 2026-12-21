/* Bluetooth audio for AniketosHEN.
 * Ported from HearBridge-PS5 (https://github.com/X-F1REBALL-X/HearBridge-PS5),
 * Copyright (C) 2026 X-F1REBALL-X, licensed under GPL-3.0-or-later. */
#include "creds.h"
#include <ps5/kernel.h>

#include <string.h>

uint64_t creds_elevate(uint64_t authid, bta_creds *saved, const char *tag)
{
    uint8_t caps[16];

    (void)tag;
    if (saved) {
        uint64_t before = kernel_get_ucred_authid(-1);
        memset(saved, 0, sizeof *saved);
        saved->authid = before;
        saved->have_caps = kernel_get_ucred_caps(-1, saved->caps) == 0;
        saved->saved = 1;
    }
    memset(caps, 0xff, sizeof caps);
    kernel_set_ucred_authid(-1, authid);
    kernel_set_ucred_caps(-1, caps);
    return kernel_get_ucred_authid(-1);
}

void creds_restore(bta_creds *saved, const char *tag)
{
    (void)tag;
    if (!saved || !saved->saved) return;
    kernel_set_ucred_authid(-1, saved->authid);
    if (saved->have_caps) kernel_set_ucred_caps(-1, saved->caps);
    saved->saved = 0;
}
