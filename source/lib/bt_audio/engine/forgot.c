/* Ported from HearBridge-PS5 (https://github.com/X-F1REBALL-X/HearBridge-PS5),
 * Copyright (C) 2026 X-F1REBALL-X, licensed under GPL-3.0-or-later. */
#include "forgot.h"

#include <string.h>

static unsigned char s_forgotten[BTA_FORGOT_MAX][6];
static int s_forgotten_count;

int bta_forgot_has(const unsigned char addr[6])
{
    for (int i = 0; i < s_forgotten_count; i++) {
        if (memcmp(s_forgotten[i], addr, 6) == 0)
            return 1;
    }
    return 0;
}

void bta_forgot_add(const unsigned char addr[6])
{
    if (bta_forgot_has(addr))
        return;
    if (s_forgotten_count == BTA_FORGOT_MAX) {
        memmove(s_forgotten[0], s_forgotten[1],
                (size_t)(BTA_FORGOT_MAX - 1) * sizeof(s_forgotten[0]));
        s_forgotten_count--;
    }
    memcpy(s_forgotten[s_forgotten_count++], addr, sizeof(s_forgotten[0]));
}

void bta_forgot_clear(const unsigned char addr[6])
{
    for (int i = 0; i < s_forgotten_count; i++) {
        if (memcmp(s_forgotten[i], addr, 6) != 0)
            continue;
        if (i + 1 < s_forgotten_count) {
            memmove(s_forgotten[i], s_forgotten[i + 1],
                    (size_t)(s_forgotten_count - i - 1) * sizeof(s_forgotten[0]));
        }
        s_forgotten_count--;
        return;
    }
}

int bta_forgot_count(void)
{
    return s_forgotten_count;
}

const unsigned char *bta_forgot_at(int i)
{
    if (i < 0 || i >= s_forgotten_count)
        return NULL;
    return s_forgotten[i];
}

int bta_forget_action(int is_current, int streaming)
{
    return is_current && streaming ? BTA_FORGET_AFTER_DISCONNECT : BTA_FORGET_NOW;
}
