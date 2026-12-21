/* Bluetooth audio for AniketosHEN.
 * Ported from HearBridge-PS5 (https://github.com/X-F1REBALL-X/HearBridge-PS5),
 * Copyright (C) 2026 X-F1REBALL-X, licensed under GPL-3.0-or-later. */
#ifndef BT_AUDIO_SDP_SERVER_H
#define BT_AUDIO_SDP_SERVER_H

int sdp_server_handle(const unsigned char *req, int len,
                      unsigned char *rsp, int rsp_max);

#endif
