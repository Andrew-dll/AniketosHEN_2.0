/* Bluetooth audio for AniketosHEN.
 * Ported from HearBridge-PS5 (https://github.com/X-F1REBALL-X/HearBridge-PS5),
 * Copyright (C) 2026 X-F1REBALL-X, licensed under GPL-3.0-or-later. */
#ifndef BT_AUDIO_VOLUME_H
#define BT_AUDIO_VOLUME_H

#define BTA_AVRCP_ABSOLUTE 2
#define BTA_AVRCP_RENDERS 8

#define BTA_VOLUME_GAIN_FULL 250
#define BTA_VOLUME_SETTLE_FRAMES 1125

enum { BTA_VOLUME_UNKNOWN = 0, BTA_VOLUME_ABSOLUTE, BTA_VOLUME_SOFTWARE };

static inline int bta_volume_mode(int avrcp_state, long frames)
{
    if (avrcp_state & (BTA_AVRCP_ABSOLUTE | BTA_AVRCP_RENDERS))
        return BTA_VOLUME_ABSOLUTE;
    return frames >= BTA_VOLUME_SETTLE_FRAMES ? BTA_VOLUME_SOFTWARE
                                              : BTA_VOLUME_UNKNOWN;
}

static inline int bta_volume_clamp_percent(int percent)
{
    return percent < 0 ? 0 : percent > 100 ? 100 : percent;
}

static inline int bta_volume_from_percent(int percent)
{
    return (bta_volume_clamp_percent(percent) * 127 + 50) / 100;
}

static inline int bta_volume_percent(int volume)
{
    if (volume < 0)
        return -1;
    return ((volume > 127 ? 127 : volume) * 100 + 63) / 127;
}

static inline int bta_gain_from_percent(int percent)
{
    return (bta_volume_clamp_percent(percent) * BTA_VOLUME_GAIN_FULL + 50) /
           100;
}

static inline int bta_gain_percent(int gain_pct)
{
    if (gain_pct < 0)
        gain_pct = 0;
    if (gain_pct > BTA_VOLUME_GAIN_FULL)
        gain_pct = BTA_VOLUME_GAIN_FULL;
    return bta_volume_clamp_percent(
        (gain_pct * 100 + BTA_VOLUME_GAIN_FULL / 2) / BTA_VOLUME_GAIN_FULL);
}

static inline int bta_volume_now(int mode, int hs_volume, int gain_pct)
{
    if (mode == BTA_VOLUME_ABSOLUTE)
        return bta_volume_percent(hs_volume);
    if (mode == BTA_VOLUME_SOFTWARE)
        return bta_gain_percent(gain_pct);
    return -1;
}

#endif
