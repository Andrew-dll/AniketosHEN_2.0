/* Bluetooth audio for AniketosHEN.
 * Ported from HearBridge-PS5 (https://github.com/X-F1REBALL-X/HearBridge-PS5),
 * Copyright (C) 2026 X-F1REBALL-X, licensed under GPL-3.0-or-later. */
#include "usb_hci_desc.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

enum { DT_INTERFACE = 4, DT_ENDPOINT = 5 };
enum { XFER_BULK = 2, XFER_INTR = 3 };

static int complete(const struct usbhci_iface *iface)
{
    return iface->evt_ep && iface->in_ep && iface->out_ep;
}

static int is_hci_iface(unsigned char cls, unsigned char sub, unsigned char proto)
{
    return proto == 0x01 && sub == 0x01 && (cls == 0xE0 || cls == 0xFF);
}

static void add_endpoint(struct usbhci_iface *iface, const uint8_t *ep)
{
    uint8_t addr = ep[2];
    unsigned type = ep[3] & 3u;
    uint16_t mps = (uint16_t)((ep[4] | (ep[5] << 8)) & 0x7FF);
    int is_in = (addr & 0x80) != 0;

    if (type == XFER_INTR && is_in && !iface->evt_ep) {
        iface->evt_ep = addr;
        iface->evt_mps = mps;
    } else if (type == XFER_BULK && is_in && !iface->in_ep) {
        iface->in_ep = addr;
        iface->in_mps = mps;
    } else if (type == XFER_BULK && !is_in) {
        if (!iface->out_ep) {
            iface->out_ep = addr;
            iface->out_mps = mps;
        } else if (!iface->spare_out_ep) {
            iface->spare_out_ep = addr;
        }
    }
}

void usbhci_pair_out_with_in(struct usbhci_iface *iface)
{
    if (iface->spare_out_ep &&
        (iface->spare_out_ep & 0x0F) == (iface->in_ep & 0x0F) &&
        (iface->out_ep & 0x0F) != (iface->in_ep & 0x0F)) {
        uint8_t tmp = iface->out_ep;
        iface->out_ep = iface->spare_out_ep;
        iface->spare_out_ep = tmp;
    }
}

int usbhci_scan(const uint8_t *data, int len, struct usbhci_iface *found)
{
    struct usbhci_iface current;
    int pos = 0;
    int count = 0;
    int inside = 0;

    memset(&current, 0, sizeof current);
    while (pos + 2 <= len) {
        int blen = data[pos];
        int type = data[pos + 1];

        if (blen < 2 || pos + blen > len)
            break;
        if (type == DT_INTERFACE && blen >= 9) {
            if (inside && complete(&current) && count < USBHCI_MAX_IFACES)
                found[count++] = current;
            memset(&current, 0, sizeof current);
            inside = data[pos + 3] == 0 &&
                     is_hci_iface(data[pos + 5], data[pos + 6], data[pos + 7]);
            current.number = data[pos + 2];
        } else if (type == DT_ENDPOINT && blen >= 7 && inside) {
            add_endpoint(&current, data + pos);
        }
        pos += blen;
    }
    if (inside && complete(&current) && count < USBHCI_MAX_IFACES)
        found[count++] = current;
    return count;
}

static void append_format(char *out, size_t cap, size_t *len, const char *fmt, ...)
{
    va_list ap;
    int written;

    if (*len >= cap)
        return;
    va_start(ap, fmt);
    written = vsnprintf(out + *len, cap - *len, fmt, ap);
    va_end(ap);
    if (written > 0)
        *len += (size_t)written;
    if (*len >= cap)
        *len = cap - 1;
}

int usbhci_describe(const uint8_t *data, int len, char *out, size_t cap)
{
    static const char *const xfer[] = { "ctrl", "iso", "bulk", "int" };
    size_t written = 0;
    int pos = 0;
    int ifaces = 0;

    if (!cap)
        return 0;
    out[0] = 0;
    while (pos + 2 <= len) {
        int blen = data[pos];
        int type = data[pos + 1];

        if (blen < 2 || pos + blen > len)
            break;
        if (type == DT_INTERFACE && blen >= 9) {
            append_format(out, cap, &written, "%sif%u.%u %02x/%02x/%02x%s",
                          ifaces ? "; " : "",
                          (unsigned)data[pos + 2], (unsigned)data[pos + 3],
                          (unsigned)data[pos + 5], (unsigned)data[pos + 6],
                          (unsigned)data[pos + 7],
                          is_hci_iface(data[pos + 5], data[pos + 6],
                                       data[pos + 7]) ? " (BT HCI)" : "");
            ifaces++;
        } else if (type == DT_ENDPOINT && blen >= 7) {
            append_format(out, cap, &written, " ep%02x %s/%u",
                          (unsigned)data[pos + 2], xfer[data[pos + 3] & 3u],
                          (unsigned)((data[pos + 4] | (data[pos + 5] << 8)) & 0x7FF));
        }
        pos += blen;
    }
    if (!ifaces)
        append_format(out, cap, &written, "no interfaces");
    return (int)written;
}
