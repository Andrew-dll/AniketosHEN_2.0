/* Bluetooth audio for AniketosHEN.
 * Ported from HearBridge-PS5 (https://github.com/X-F1REBALL-X/HearBridge-PS5),
 * Copyright (C) 2026 X-F1REBALL-X, licensed under GPL-3.0-or-later. */
#include "hci_evasm.h"

#include <string.h>

void hci_evasm_reset(struct hci_evasm *state)
{
    memset(state, 0, sizeof *state);
}

void hci_evasm_push(struct hci_evasm *state, const uint8_t *chunk, int len,
                    long now, hci_evasm_cb on_event, void *user)
{
    int space, event_len, rest, take;

    if (state->fill > 0 && now - state->last_ms > HCI_EVASM_STALE_MS) {
        state->abandoned++;
        state->fill = 0;
    }
    state->last_ms = now;
    while (len > 0) {
        space = (int)sizeof state->acc - state->fill;
        take = len < space ? len : space;
        if (take <= 0)
            break;
        memcpy(state->acc + state->fill, chunk, (size_t)take);
        state->fill += take;
        chunk += take;
        len -= take;

        while (state->fill >= 2) {
            event_len = 2 + state->acc[1];
            if (state->fill < event_len)
                break;
            on_event(user, state->acc, event_len);
            rest = state->fill - event_len;
            memmove(state->acc, state->acc + event_len, (size_t)rest);
            state->fill = rest;
        }
    }
}
