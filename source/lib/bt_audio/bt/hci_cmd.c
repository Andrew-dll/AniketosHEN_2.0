/* Bluetooth audio for AniketosHEN.
 * Ported from HearBridge-PS5 (https://github.com/X-F1REBALL-X/HearBridge-PS5),
 * Copyright (C) 2026 X-F1REBALL-X, licensed under GPL-3.0-or-later. */
#include "hci_cmd.h"
#include "util.h"

#include <stdio.h>
#include <string.h>

enum {
    HCI_EVT_CMD_COMPLETE = 0x0E,
    HCI_EVT_CMD_STATUS = 0x0F,
    HCI_EVT_VENDOR = 0xFF,
    HCI_EVT_MIN_LEN = 6,
    HCI_VENDOR_EVT_MIN_LEN = 2,
    HCI_PUMP_TIMEOUT_MS = 20,
    HCI_CMD_ATTEMPTS = 3,
    HCI_CMD_TIMEOUT_MS = 1000,
    HCI_CMD_FINAL_TIMEOUT_MS = 3000,
    HCI_VENDOR_TIMEOUT_MS = 2000,
    HCI_SCAN_ENABLE_OFFSET = 6,
    HCI_SCAN_PAGE_ENABLE = 0x02
};

void hci_addr_str(const unsigned char addr[6], char buf[18])
{
    snprintf(buf, 18, "%02X:%02X:%02X:%02X:%02X:%02X",
             addr[5], addr[4], addr[3], addr[2], addr[1], addr[0]);
}

static int cmd_sync(hci_t hci, unsigned op, const void *params, int plen,
                    unsigned char *out, int *out_len, int out_max,
                    int attempts, int timeout_ms, int final_timeout_ms)
{
    int attempt;

    if (!hci.ops || !hci.ctx) return 0;
    if (out_len) *out_len = 0;

    for (attempt = 1; attempt <= attempts; attempt++) {
        long deadline = now_ms() + (attempt == attempts ? final_timeout_ms : timeout_ms);
        unsigned char ev[HCI_PKT_MAX];

        if (!hci.ops->cmd(hci.ctx, op, params, plen)) {
            return 0;
        }

        while (now_ms() < deadline) {
            int n;
            int pump_rc = hci.ops->pump(hci.ctx, HCI_PUMP_TIMEOUT_MS);

            if (pump_rc < 0) {
                return 0;
            }
            while ((n = hci.ops->next_event(hci.ctx, ev, (int)sizeof ev)) > 0) {
                if (ev[0] == HCI_EVT_CMD_COMPLETE && n >= HCI_EVT_MIN_LEN) {
                    unsigned event_opcode = (unsigned)ev[3] | ((unsigned)ev[4] << 8);

                    if (event_opcode == op) {
                        if (out && out_len && out_max > 0) {
                            int copy = n < out_max ? n : out_max;
                            memcpy(out, ev, (size_t)copy);
                            *out_len = copy;
                        }
                        return ev[5] == 0;
                    }
                }
            }
            while (hci.ops->next_acl(hci.ctx, ev, (int)sizeof ev) > 0) { }
        }
    }
    if (hci.ops->diag) hci.ops->diag(hci.ctx);
    return 0;
}

int hci_cmd_sync(hci_t hci, unsigned op, const void *params, int plen,
                 unsigned char *out, int *out_len, int out_max)
{
    return cmd_sync(hci, op, params, plen, out, out_len, out_max,
                    HCI_CMD_ATTEMPTS, HCI_CMD_TIMEOUT_MS, HCI_CMD_FINAL_TIMEOUT_MS);
}

int hci_cmd_sync_once(hci_t hci, unsigned op, const void *params, int plen,
                      unsigned char *out, int *out_len, int out_max)
{
    return cmd_sync(hci, op, params, plen, out, out_len, out_max,
                    1, HCI_CMD_FINAL_TIMEOUT_MS, HCI_CMD_FINAL_TIMEOUT_MS);
}

int hci_cmd_vendor(hci_t hci, unsigned op, const void *params, int plen,
                   unsigned char *out, int *out_len, int out_max)
{
    long deadline;
    unsigned char ev[HCI_PKT_MAX];
    int saw_complete = 0;

    if (!hci.ops || !hci.ctx) return 0;
    if (out_len) *out_len = 0;
    if (!hci.ops->cmd(hci.ctx, op, params, plen)) {
        return 0;
    }
    deadline = now_ms() + HCI_VENDOR_TIMEOUT_MS;
    while (now_ms() < deadline) {
        int n;
        int pump_rc = hci.ops->pump(hci.ctx, HCI_PUMP_TIMEOUT_MS);

        if (pump_rc < 0) {
            return 0;
        }
        while ((n = hci.ops->next_event(hci.ctx, ev, (int)sizeof ev)) > 0) {
            if (ev[0] == HCI_EVT_VENDOR && n >= HCI_VENDOR_EVT_MIN_LEN) {
                int payload_len = n - HCI_VENDOR_EVT_MIN_LEN;

                if (out && out_len && out_max > 0) {
                    int copy = payload_len < out_max ? payload_len : out_max;
                    if (copy > 0) memcpy(out, ev + HCI_VENDOR_EVT_MIN_LEN, (size_t)copy);
                    *out_len = copy;
                }
                return 1;
            }
            if (ev[0] == HCI_EVT_CMD_COMPLETE && n >= HCI_EVT_MIN_LEN) {
                unsigned event_opcode = (unsigned)ev[3] | ((unsigned)ev[4] << 8);

                if (event_opcode == op) {
                    if (ev[5] != 0) {
                        return 0;
                    }
                    saw_complete = 1;
                }
            }
        }
        while (hci.ops->next_acl(hci.ctx, ev, (int)sizeof ev) > 0) { }
    }
    if (saw_complete) {
        if (out_len) *out_len = 0;
        return 1;
    }
    return 0;
}

int hci_cmd_status(hci_t hci, unsigned op, const void *params, int plen)
{
    int attempt;

    if (!hci.ops || !hci.ctx) return 0;

    for (attempt = 1; attempt <= HCI_CMD_ATTEMPTS; attempt++) {
        long deadline = now_ms() + (attempt == HCI_CMD_ATTEMPTS
                                    ? HCI_CMD_FINAL_TIMEOUT_MS : HCI_CMD_TIMEOUT_MS);
        unsigned char ev[HCI_PKT_MAX];

        if (!hci.ops->cmd(hci.ctx, op, params, plen)) {
            return 0;
        }

        while (now_ms() < deadline) {
            int n;
            int pump_rc = hci.ops->pump(hci.ctx, HCI_PUMP_TIMEOUT_MS);

            if (pump_rc < 0) {
                return 0;
            }
            while ((n = hci.ops->next_event(hci.ctx, ev, (int)sizeof ev)) > 0) {
                if (ev[0] == HCI_EVT_CMD_STATUS && n >= HCI_EVT_MIN_LEN) {
                    unsigned event_opcode = (unsigned)ev[4] | ((unsigned)ev[5] << 8);

                    if (event_opcode == op) {
                        return ev[2] == 0;
                    }
                }
            }
            while (hci.ops->next_acl(hci.ctx, ev, (int)sizeof ev) > 0) { }
        }
    }
    if (hci.ops->diag) hci.ops->diag(hci.ctx);
    return 0;
}

static int s_scan_depth;
static int s_scan_saved = -1;
static int s_scan_pause_on;
static int s_mediatek;

void hci_scan_pause_enable(int on)
{
    s_scan_pause_on = on;
    if (!on) {
        s_scan_depth = 0;
        s_scan_saved = -1;
    }
}

void hci_set_mediatek(int on)
{
    s_mediatek = on;
}

int hci_is_mediatek(void)
{
    return s_mediatek;
}

static void scan_pause(hci_t hci, int keep_page)
{
    unsigned char cc[16];
    unsigned char off = 0;
    int cc_len = 0;

    if (!s_scan_pause_on) return;
    if (s_scan_depth++ > 0) return;
    s_scan_saved = -1;
    if (hci_cmd_sync(hci, BTA_OP_READ_SCAN_ENABLE, NULL, 0, cc, &cc_len, (int)sizeof cc)
        && cc_len >= HCI_SCAN_ENABLE_OFFSET + 1)
        s_scan_saved = cc[HCI_SCAN_ENABLE_OFFSET];
    if (s_scan_saved == 0) return;
    if (keep_page) {
        off = (unsigned char)(s_scan_saved > 0
                              ? (s_scan_saved & HCI_SCAN_PAGE_ENABLE)
                              : HCI_SCAN_PAGE_ENABLE);
        if (off == s_scan_saved) return;
    }
    (void)hci_cmd_sync(hci, BTA_OP_WRITE_SCAN_ENABLE, &off, 1, NULL, NULL, 0);
    if (s_scan_saved < 0) s_scan_saved = HCI_SCAN_PAGE_ENABLE;
}

void hci_scan_pause(hci_t hci, const char *why)
{
    (void)why;
    scan_pause(hci, 1);
}

void hci_scan_pause_page(hci_t hci, const char *why)
{
    (void)why;
    scan_pause(hci, 0);
}

void hci_scan_resume(hci_t hci)
{
    unsigned char value;

    if (!s_scan_pause_on) return;
    if (s_scan_depth <= 0 || --s_scan_depth > 0) return;
    if (s_scan_saved <= 0) {
        s_scan_saved = -1;
        return;
    }
    value = (unsigned char)s_scan_saved;
    (void)hci_cmd_sync(hci, BTA_OP_WRITE_SCAN_ENABLE, &value, 1, NULL, NULL, 0);
    s_scan_saved = -1;
}

void hci_scan_release(hci_t hci)
{
    unsigned char value;

    if (s_scan_depth <= 0) return;
    s_scan_depth = 0;
    if (s_scan_saved > 0 && hci.ops && hci.ctx && hci.ops->cmd) {
        value = (unsigned char)s_scan_saved;
        (void)hci.ops->cmd(hci.ctx, BTA_OP_WRITE_SCAN_ENABLE, &value, 1);
    }
    s_scan_saved = -1;
}

void hci_scan_check(hci_t hci)
{
    unsigned char cc[16];
    unsigned char value;
    int cc_len = 0;

    if (!s_scan_pause_on) return;
    if (!hci_cmd_sync(hci, BTA_OP_READ_SCAN_ENABLE, NULL, 0, cc, &cc_len, (int)sizeof cc)
        || cc_len < HCI_SCAN_ENABLE_OFFSET + 1)
        return;
    if (cc[HCI_SCAN_ENABLE_OFFSET] & HCI_SCAN_PAGE_ENABLE) return;
    value = (unsigned char)(cc[HCI_SCAN_ENABLE_OFFSET] | HCI_SCAN_PAGE_ENABLE);
    (void)hci_cmd_sync(hci, BTA_OP_WRITE_SCAN_ENABLE, &value, 1, NULL, NULL, 0);
}
