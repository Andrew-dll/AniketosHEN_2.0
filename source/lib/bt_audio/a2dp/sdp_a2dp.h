/* Bluetooth audio for AniketosHEN.
 * Ported from HearBridge-PS5 (https://github.com/X-F1REBALL-X/HearBridge-PS5),
 * Copyright (C) 2026 X-F1REBALL-X, licensed under GPL-3.0-or-later. */
#ifndef BT_AUDIO_SDP_A2DP_H
#define BT_AUDIO_SDP_A2DP_H

#include "btlink.h"

unsigned sdp_find_avdtp_psm(btlink *link, int timeout_ms);
int sdp_probe_a2dp_sink(btlink *link, int timeout_ms, unsigned *psm);

static inline unsigned sdp_avdtp_psm_or_default(unsigned psm)
{
    return psm ? psm : BTLINK_PSM_AVDTP;
}

extern int sdp_one_round;

#endif
