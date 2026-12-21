/* Bluetooth audio for AniketosHEN.
 * Ported from HearBridge-PS5 (https://github.com/X-F1REBALL-X/HearBridge-PS5),
 * Copyright (C) 2026 X-F1REBALL-X, licensed under GPL-3.0-or-later. */
#include "adapter.h"

#include <stdio.h>
#include <unistd.h>

#include "btchip.h"
#include "hci_cmd.h"
#include "hci_usb.h"
#include "realtek_fw.h"
#include "host_bdaddr.h"

static const unsigned char s_cod[3] = { 0x00, 0x04, 0x00 };

static const unsigned char s_evmask[8] = {
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xBF, 0x7D
};

static const unsigned char s_evmask_csr[8] = {
    0xFF, 0xFF, 0xFB, 0xFF, 0x07, 0xF8, 0xBF, 0x3D
};

static const unsigned char s_page_timeout[2] = { 0x00, 0x40 };

static void set_error(char *why, int cap, const char *text)
{
    if (why && cap > 0)
        snprintf(why, (size_t)cap, "%s", text);
}

static void set_event_mask(hci_t hci, const unsigned char mask[8])
{
    (void)hci_cmd_sync(hci, BTA_OP_SET_EVENT_MASK, mask, 8, NULL, NULL, 0);
}

static int controller_is_realtek(hci_t hci)
{
    unsigned char resp[64];
    int resp_len = 0;
    bta_chip_identity id;

    if (!hci_cmd_sync(hci, BTA_OP_READ_LOCAL_VERSION, NULL, 0, resp, &resp_len,
                      (int)sizeof resp))
        return 0;
    return bta_chip_identity_from_cc(resp, resp_len, &id) && id.manufacturer == 0x005d;
}

int bt_adapter_bringup(hci_t hci, int external, char *why, int why_cap)
{
    unsigned char resp[64], name[248] = "PlayStation 5";
    int resp_len = 0;
    int vid = -1, pid = -1, known, is_csr, is_realtek;
    unsigned char value;

    if (why && why_cap > 0) why[0] = 0;
    if (!external) return 1;

    if (!hci_cmd_sync(hci, BTA_OP_RESET, NULL, 0, resp, &resp_len, (int)sizeof resp)) {
        set_error(why, why_cap, "the adapter did not answer HCI Reset");
        return 0;
    }

    known = hci_usb_chip(&vid, &pid);
    is_csr = known && btchip_is_csr(vid);
    is_realtek = known && btchip_is_realtek(vid);

    if (!is_csr)
        usleep(250 * 1000);

    if (!is_csr && !is_realtek && (!known || !btchip_vendor(vid)))
        is_realtek = controller_is_realtek(hci);

    {
        unsigned char want[6];
        if (!is_csr && is_realtek && bta_host_bdaddr_load(want))
            bta_rtl_bdaddr_override(want);
    }

    if (is_csr) {
        set_event_mask(hci, s_evmask_csr);
    } else {
        set_event_mask(hci, s_evmask);
        value = 0;
        (void)hci_cmd_sync(hci, BTA_OP_SET_EVENT_FILTER, &value, 1, NULL, NULL, 0);
    }

    if (!bta_rtl_prepare(hci, why, why_cap)) {
        bta_rtl_bdaddr_override(NULL);
        return 0;
    }
    bta_rtl_bdaddr_override(NULL);

    {
        bta_host_bdaddr_sync_usb(hci, is_csr, is_realtek);
        if (!hci_cmd_sync(hci, BTA_OP_READ_BD_ADDR, NULL, 0, resp, &resp_len,
                          (int)sizeof resp)) {
            set_error(why, why_cap, "adapter USB went away after BD_ADDR sync");
            return 0;
        }
        if (is_csr)
            set_event_mask(hci, s_evmask_csr);
        else if (is_realtek)
            set_event_mask(hci, s_evmask);
    }

    if (hci_cmd_sync(hci, BTA_OP_READ_LOCAL_FEATURES, NULL, 0, resp, &resp_len,
                     (int)sizeof resp) &&
        resp_len >= 14 && (resp[10] & 0x20)) {
        set_error(why, why_cap, "this adapter has no Bluetooth Classic (BR/EDR); audio needs it");
        return 0;
    }

    value = is_csr ? 1 : 2;
    (void)hci_cmd_sync(hci, BTA_OP_WRITE_INQUIRY_MODE, &value, 1, NULL, NULL, 0);

    value = 1;
    (void)hci_cmd_sync(hci, BTA_OP_WRITE_SSP_MODE, &value, 1, NULL, NULL, 0);

    if (is_csr)
        (void)hci_cmd_sync(hci, BTA_OP_WRITE_PAGE_TIMEOUT, s_page_timeout, 2, NULL, NULL, 0);

    (void)hci_cmd_sync(hci, BTA_OP_WRITE_CLASS_OF_DEV, s_cod, 3, NULL, NULL, 0);
    (void)hci_cmd_sync(hci, BTA_OP_WRITE_LOCAL_NAME, name, (int)sizeof name, NULL, NULL, 0);

    value = 2;
    (void)hci_cmd_sync(hci, BTA_OP_WRITE_SCAN_ENABLE, &value, 1, NULL, NULL, 0);

    return 1;
}
