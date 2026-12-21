/* Bluetooth audio for AniketosHEN.
 * Ported from HearBridge-PS5 (https://github.com/X-F1REBALL-X/HearBridge-PS5),
 * Copyright (C) 2026 X-F1REBALL-X, licensed under GPL-3.0-or-later. */
#include "acl_track.h"
#include <string.h>

#define TRACK_MAX 12
#define HCI_HANDLE_MASK 0x0FFF
#define CLOCK_VALID 0x8000
#define HCI_LINK_TYPE_ACL 0x01
#define HCI_STATUS_CONNECTION_EXISTS 0x0B

enum hci_event_code {
    HCI_EV_INQUIRY_RESULT = 0x02,
    HCI_EV_CONNECTION_COMPLETE = 0x03,
    HCI_EV_CONNECTION_REQUEST = 0x04,
    HCI_EV_DISCONNECTION_COMPLETE = 0x05,
    HCI_EV_READ_CLOCK_OFFSET_COMPLETE = 0x1C,
    HCI_EV_INQUIRY_RESULT_WITH_RSSI = 0x22,
    HCI_EV_EXTENDED_INQUIRY_RESULT = 0x2F
};

enum slot_action {
    SLOT_FIND,
    SLOT_CREATE,
    SLOT_CREATE_IF_FREE
};

typedef struct {
    unsigned char addr[6];
    unsigned char psrm;
    int used;
    unsigned handle;
    unsigned any_handle;
    unsigned any_epoch;
    unsigned clock;
    long req_ms;
} acl_track_entry;

static unsigned s_epoch[0x1000];
static acl_track_entry s_tracks[TRACK_MAX];

static unsigned read_handle(const unsigned char *p)
{
    return ((unsigned)p[0] | ((unsigned)p[1] << 8)) & HCI_HANDLE_MASK;
}

static unsigned read_clock(const unsigned char *p)
{
    return ((unsigned)p[0] | ((unsigned)p[1] << 8)) | CLOCK_VALID;
}

static void bump_epoch(unsigned handle)
{
    s_epoch[handle & HCI_HANDLE_MASK]++;
}

static int slot_get(const unsigned char addr[6], enum slot_action action)
{
    int i;
    int free_slot = -1;

    for (i = 0; i < TRACK_MAX; i++) {
        if (s_tracks[i].used && memcmp(s_tracks[i].addr, addr, 6) == 0)
            return i;
        if (!s_tracks[i].used && free_slot < 0)
            free_slot = i;
    }
    if (action == SLOT_FIND) return -1;
    if (free_slot < 0) {
        if (action == SLOT_CREATE_IF_FREE) return -1;
        free_slot = 0;
    }
    memset(&s_tracks[free_slot], 0, sizeof s_tracks[free_slot]);
    memcpy(s_tracks[free_slot].addr, addr, 6);
    s_tracks[free_slot].used = 1;
    s_tracks[free_slot].req_ms = -1;
    return free_slot;
}

static void handle_connection_request(const unsigned char *ev, long now)
{
    int i = slot_get(ev + 2, SLOT_CREATE);
    s_tracks[i].req_ms = now;
}

static void handle_connection_complete(const unsigned char *ev)
{
    int status = ev[2];
    int encrypted = ev[12] == 0x01;
    unsigned handle = read_handle(ev + 3);
    int i;

    if (status == 0)
        i = slot_get(ev + 5, encrypted ? SLOT_CREATE : SLOT_CREATE_IF_FREE);
    else
        i = slot_get(ev + 5, SLOT_FIND);
    if (i < 0) return;
    if (status != HCI_STATUS_CONNECTION_EXISTS) s_tracks[i].req_ms = -1;
    if (status != 0) return;
    if (encrypted) s_tracks[i].handle = handle;
    s_tracks[i].any_handle = handle;
    s_tracks[i].any_epoch = s_epoch[handle];
}

static void handle_disconnection_complete(const unsigned char *ev)
{
    unsigned handle = read_handle(ev + 3);
    int i;

    for (i = 0; i < TRACK_MAX; i++) {
        if (!s_tracks[i].used) continue;
        if (s_tracks[i].handle == handle) s_tracks[i].handle = 0;
        if (s_tracks[i].any_handle == handle) s_tracks[i].any_handle = 0;
    }
}

static void handle_clock_offset(const unsigned char *ev)
{
    unsigned handle = read_handle(ev + 3);
    unsigned clock = read_clock(ev + 5);
    int i;

    for (i = 0; i < TRACK_MAX; i++) {
        if (!s_tracks[i].used || !handle) continue;
        if (s_tracks[i].handle != handle && s_tracks[i].any_handle != handle)
            continue;
        s_tracks[i].clock = clock;
        if (!s_tracks[i].psrm) s_tracks[i].psrm = 0x01;
    }
}

static void handle_inquiry_result(const unsigned char *ev, int n)
{
    int count = ev[2];
    int k;

    if (n < 3 + count * 14) return;
    for (k = 0; k < count; k++) {
        const unsigned char *rec = ev + 3 + 14 * k;
        int i = slot_get(rec, SLOT_CREATE);
        s_tracks[i].psrm = rec[6];
        s_tracks[i].clock = read_clock(rec + 12);
    }
}

static void handle_inquiry_result_with_rssi(const unsigned char *ev, int n)
{
    int count = ev[2];
    int k;

    if (n < 3 + count * 14) return;
    for (k = 0; k < count; k++) {
        const unsigned char *rec = ev + 3 + 14 * k;
        int i = slot_get(rec, SLOT_CREATE);
        s_tracks[i].psrm = rec[6];
        s_tracks[i].clock = read_clock(rec + 11);
    }
}

static void handle_extended_inquiry_result(const unsigned char *ev)
{
    const unsigned char *rec = ev + 3;
    int i = slot_get(rec, SLOT_CREATE);
    s_tracks[i].psrm = rec[6];
    s_tracks[i].clock = read_clock(rec + 11);
}

void acl_track_event(const unsigned char *ev, int n, long now)
{
    if (!ev || n < 2) return;

    if (ev[0] == HCI_EV_CONNECTION_COMPLETE && n >= 13 && ev[2] == 0 &&
        ev[11] == HCI_LINK_TYPE_ACL)
        bump_epoch(read_handle(ev + 3));
    else if (ev[0] == HCI_EV_DISCONNECTION_COMPLETE && n >= 6 && ev[2] == 0)
        bump_epoch(read_handle(ev + 3));

    switch (ev[0]) {
    case HCI_EV_INQUIRY_RESULT:
        if (n >= 3) handle_inquiry_result(ev, n);
        break;
    case HCI_EV_CONNECTION_COMPLETE:
        if (n >= 13 && ev[11] == HCI_LINK_TYPE_ACL) handle_connection_complete(ev);
        break;
    case HCI_EV_CONNECTION_REQUEST:
        if (n >= 12 && ev[11] == HCI_LINK_TYPE_ACL) handle_connection_request(ev, now);
        break;
    case HCI_EV_DISCONNECTION_COMPLETE:
        if (n >= 6 && ev[2] == 0) handle_disconnection_complete(ev);
        break;
    case HCI_EV_READ_CLOCK_OFFSET_COMPLETE:
        if (n >= 7 && ev[2] == 0) handle_clock_offset(ev);
        break;
    case HCI_EV_INQUIRY_RESULT_WITH_RSSI:
        if (n >= 17) handle_inquiry_result_with_rssi(ev, n);
        break;
    case HCI_EV_EXTENDED_INQUIRY_RESULT:
        if (n >= 17 && ev[2] >= 1) handle_extended_inquiry_result(ev);
        break;
    }
}

int acl_track_page_params(const unsigned char addr[6], unsigned char *psrm, unsigned *clock)
{
    int i = slot_get(addr, SLOT_FIND);
    if (i < 0 || !(s_tracks[i].clock & CLOCK_VALID)) return 0;
    if (psrm) *psrm = s_tracks[i].psrm == 2 ? 2 : 1;
    if (clock) *clock = s_tracks[i].clock;
    return 1;
}

unsigned acl_track_handle(const unsigned char addr[6])
{
    int i = slot_get(addr, SLOT_FIND);
    return i >= 0 ? s_tracks[i].handle : 0;
}

unsigned acl_track_any_handle(const unsigned char addr[6])
{
    int i = slot_get(addr, SLOT_FIND);
    unsigned handle;

    if (i < 0) return 0;
    handle = s_tracks[i].any_handle;
    if (!handle || s_epoch[handle] != s_tracks[i].any_epoch) return 0;
    return handle;
}

long acl_track_request_age(const unsigned char addr[6], long now)
{
    int i = slot_get(addr, SLOT_FIND);
    if (i < 0 || s_tracks[i].req_ms < 0) return -1;
    return now - s_tracks[i].req_ms;
}

void acl_track_request_clear(const unsigned char addr[6])
{
    int i = slot_get(addr, SLOT_FIND);
    if (i >= 0) s_tracks[i].req_ms = -1;
}

unsigned acl_track_handle_epoch(unsigned handle)
{
    return s_epoch[handle & HCI_HANDLE_MASK];
}
