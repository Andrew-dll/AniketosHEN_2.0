/* Bluetooth audio for AniketosHEN.
 * Ported from HearBridge-PS5 (https://github.com/X-F1REBALL-X/HearBridge-PS5),
 * Copyright (C) 2026 X-F1REBALL-X, licensed under GPL-3.0-or-later. */
#ifndef BT_AUDIO_BTLINK_H
#define BT_AUDIO_BTLINK_H

#include "hci.h"

#define BTLINK_CID_SIGNALING 0x0001
#define BTLINK_PSM_SDP       0x0001
#define BTLINK_PSM_RFCOMM    0x0003
#define BTLINK_PSM_AVDTP     0x0019
#define BTLINK_PSM_AVCTP     0x0017
#define BTLINK_PSM_AVCTP_BR  0x001B

#define BTLINK_CHAN_MAX 16
#define BTLINK_RX_MAX   1024

typedef struct btlink btlink;

typedef void (*btlink_rx_fn)(void *ud, unsigned scid,
                             const unsigned char *d, int len);

btlink *btlink_create(hci_t hci, int acl_mtu, int acl_buffers);
void btlink_destroy(btlink *link);

int btlink_connect(btlink *link, const unsigned char addr[6],
                   unsigned char psrm, unsigned clock_offset,
                   const unsigned char *link_key, unsigned char key_type,
                   char *name_inout, int name_max, int timeout_ms);

int btlink_is_up(const btlink *link);
unsigned btlink_handle(const btlink *link);
const unsigned char *btlink_addr(const btlink *link);

void btlink_disconnect(btlink *link);
int btlink_last_close_confirmed(void);
int btlink_own_acl_pending(void);
int btlink_last_connect_fail(void);
int btlink_last_disc_reason(void);
int btlink_adopt(btlink *link, unsigned handle, const unsigned char addr[6],
                 const unsigned char link_key[16], unsigned char key_type,
                 const char *name);
int btlink_drop_handle(btlink *link, unsigned handle, int wait_ms);
extern int (*btlink_abort_connect)(const unsigned char addr[6]);
extern int (*btlink_press_is_for)(const unsigned char addr[6]);
extern int (*btlink_saved_peer)(const unsigned char addr[6]);
void btlink_reject_request(hci_t hci, const unsigned char addr[6], unsigned char reason);
void btlink_accept_request(hci_t hci, const unsigned char addr[6], int stay_peripheral);
void btlink_hci_disconnect(hci_t hci, unsigned handle, unsigned char reason);
int btlink_is_incoming(const btlink *link);
void btlink_page_scan_hold(hci_t hci, int on);
void btlink_release(hci_t hci);
extern void (*btlink_on_acl_up)(const unsigned char addr[6]);

int btlink_drop_stale(btlink *link, const unsigned char addr[6]);

int btlink_pump(btlink *link, int timeout_ms);

unsigned btlink_chan_open(btlink *link, unsigned psm, int timeout_ms);
void btlink_chan_close(btlink *link, unsigned scid);
void btlink_chan_close_psm(btlink *link, unsigned psm);
void btlink_close_inbound_sdp(btlink *link);
int btlink_chan_is_open(const btlink *link, unsigned scid);
unsigned btlink_chan_find_psm(const btlink *link, unsigned psm);

int btlink_l2_send(btlink *link, unsigned scid, const unsigned char *d, int len);

void btlink_set_inbound_rx(btlink *link, unsigned psm, btlink_rx_fn fn, void *ud);
void btlink_avrcp_set_volume(btlink *link, int vol);
int btlink_avrcp_volume(btlink *link, int *changed);
int btlink_avrcp_state(const btlink *link);
int btlink_avrcp_connect(btlink *link);
int btlink_avrcp_battery(const btlink *link);
int btlink_avrcp_requery(btlink *link);
void btlink_avrcp_stats(const btlink *link, unsigned long *cmds, unsigned long *rsps,
                        unsigned long *reports, int *refused);
int btlink_hfp_battery(const btlink *link);
int btlink_hfp_battery_src(const btlink *link);
int btlink_avrcp_headset_moves(const btlink *link);
void btlink_avrcp_seek_volume(btlink *link, int on);
void btlink_avrcp_key_flush(btlink *link);
void btlink_link_quality(const btlink *link, int *rssi, int *lq);

void btlink_set_rx(btlink *link, unsigned scid, btlink_rx_fn fn, void *ud);
void btlink_set_cfg_timeout(btlink *link, long ms);

int btlink_wait_rx(btlink *link, unsigned scid, unsigned char *out, int max,
                   int timeout_ms);

int btlink_media_rebind_due(btlink *link, unsigned scid);
unsigned btlink_chan_peer_mtu(const btlink *link, unsigned scid);
int btlink_l2_send_media(btlink *link, unsigned scid, const unsigned char *d, int len);
long btlink_tx_dropped(const btlink *link);
long btlink_acl_gap_avg(const btlink *link);
long btlink_ms_since_credit(const btlink *link);
int btlink_tx_queue_max(void);
int btlink_media_cap(const btlink *link);
void btlink_set_media_cap(btlink *link, int n);
void btlink_set_media_pace(btlink *link, long ms_per_packet);
void btlink_tx_counters(const btlink *link, unsigned long *sent, unsigned long *credits,
                        int *limit);
int btlink_tx_backlog(const btlink *link);
int btlink_media_trim(btlink *link, int keep);

unsigned btlink_chan_find_inbound(const btlink *link, unsigned psm);
unsigned btlink_chan_find_inbound_other(const btlink *link, unsigned psm, unsigned not_scid);

int btlink_accept(btlink *link, const unsigned char (*addrs)[6],
                  const unsigned char (*keys)[16], const unsigned char *key_types,
                  int n, int timeout_ms, int *which);

#endif
