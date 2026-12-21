/* Bluetooth audio for AniketosHEN.
 * Ported from HearBridge-PS5 (https://github.com/X-F1REBALL-X/HearBridge-PS5),
 * Copyright (C) 2026 X-F1REBALL-X, licensed under GPL-3.0-or-later. */
#ifndef BTA_ACL_TRACK_H
#define BTA_ACL_TRACK_H

void acl_track_event(const unsigned char *ev, int n, long now_ms);
unsigned acl_track_handle(const unsigned char addr[6]);
unsigned acl_track_any_handle(const unsigned char addr[6]);
long acl_track_request_age(const unsigned char addr[6], long now_ms);
void acl_track_request_clear(const unsigned char addr[6]);
#define ACL_REQ_PENDING_MS 20000
unsigned acl_track_handle_epoch(unsigned handle);
int acl_track_page_params(const unsigned char addr[6], unsigned char *psrm, unsigned *clock);

#endif
