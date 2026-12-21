/* Bluetooth audio for AniketosHEN.
 * Ported from HearBridge-PS5 (https://github.com/X-F1REBALL-X/HearBridge-PS5),
 * Copyright (C) 2026 X-F1REBALL-X, licensed under GPL-3.0-or-later. */
#include "util.h"

#include <time.h>

long (*ph_clock_hook)(void) = 0;

long now_ms(void)
{
    struct timespec ts;

    if (ph_clock_hook)
        return ph_clock_hook();
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long)ts.tv_sec * 1000L + (long)(ts.tv_nsec / 1000000L);
}
