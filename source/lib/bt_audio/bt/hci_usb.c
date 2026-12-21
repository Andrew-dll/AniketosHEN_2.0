/* Bluetooth audio for AniketosHEN.
 * Ported from HearBridge-PS5 (https://github.com/X-F1REBALL-X/HearBridge-PS5),
 * Copyright (C) 2026 X-F1REBALL-X, licensed under GPL-3.0-or-later. */
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include <ps5/kernel.h>

#include <dev/usb/usb.h>
#include <dev/usb/usb_ioctl.h>

#include "acl_track.h"
#include "adapter_pref.h"
#include "btchip.h"
#include "diag.h"
#include "hci_cmd.h"
#include "hci_usb.h"
#include "stop.h"
#include "txpath.h"
#include "usb_hci_desc.h"
#include "util.h"

enum {
    RING_DEPTH      = 64,
    READS_EVT       = 40,
    READS_ACL       = 20,
    STALL_SWITCH_MS = 500,
    OP_DISCONNECT   = 0x0406,
    DEF_EVT_EP      = 0x82,
    DEF_ACLIN_EP    = 0x81,
    DEF_ACLOUT_EP   = 0x01,
    EXT_EVT_EP      = 0x81,
    EXT_ACLIN_EP    = 0x82,
    EXT_ACLOUT_EP   = 0x02,
    DEF_MPS         = 16,
};

#define SLOT_EVT0   0
#define SLOT_ACL0   (SLOT_EVT0 + READS_EVT)
#define SLOT_OUT    (SLOT_ACL0 + READS_ACL)
#define SLOT_SPARE  (SLOT_OUT + 1)
#define SLOT_COUNT  (SLOT_SPARE + 1)

struct pkt {
    uint16_t len;
    unsigned char data[HCI_PKT_MAX];
};

struct ring {
    struct pkt item[RING_DEPTH];
    unsigned   head;
    unsigned   count;
};

struct slot {
    int       open;
    int       busy;
    void     *bufp;
    uint32_t  len;
    unsigned char buf[HCI_PKT_MAX];
};

void (*hci_usb_conn_req_hook)(hci_t hci, const unsigned char *ev, int n);

#define CREQ_MAX 4
static unsigned char s_creq[CREQ_MAX][16];
static int s_creq_count;

struct usb_hci {
    int    fd;
    int    dead;
    int    external;
    char   node[32];
    struct usbhci_iface ifc;
    struct usb_fs_endpoint fsep[SLOT_COUNT];
    struct slot slots[SLOT_COUNT];
    int    tx_slot;
    long   tx_since;
    bta_txpath txpath;
    struct ring evt_ring;
    struct ring acl_ring;
    struct ring tx_ring;
};

static struct usb_hci *s_open;
static int s_chip_vid = -1;
static int s_chip_pid = -1;
static int s_settle_usb_ms;

static void ring_put(struct ring *ring, const unsigned char *data, int len)
{
    struct pkt *pkt;

    if (len <= 0)
        return;
    if (len > HCI_PKT_MAX)
        len = HCI_PKT_MAX;
    if (ring->count == RING_DEPTH) {
        ring->head = (ring->head + 1) % RING_DEPTH;
        ring->count--;
    }
    pkt = &ring->item[(ring->head + ring->count) % RING_DEPTH];
    pkt->len = (uint16_t)len;
    memcpy(pkt->data, data, (size_t)len);
    ring->count++;
}

static const struct pkt *ring_peek(const struct ring *ring)
{
    return ring->count ? &ring->item[ring->head] : NULL;
}

static void ring_drop(struct ring *ring)
{
    if (!ring->count)
        return;
    ring->head = (ring->head + 1) % RING_DEPTH;
    ring->count--;
}

static int ring_drop_handle(struct ring *ring, int handle, int keep_head)
{
    unsigned i, out = 0, count = ring->count;
    int removed = 0;

    for (i = 0; i < count; i++) {
        struct pkt *pkt = &ring->item[(ring->head + i) % RING_DEPTH];

        if ((i || !keep_head) && bta_acl_frame_handle(pkt->data, pkt->len) == handle) {
            removed++;
            continue;
        }
        if (out != i)
            ring->item[(ring->head + out) % RING_DEPTH] = *pkt;
        out++;
    }
    ring->count = out;
    return removed;
}

static int ring_take(struct ring *ring, unsigned char *dst, int cap)
{
    const struct pkt *pkt = ring_peek(ring);
    int len;

    if (!pkt || !dst || cap <= 0)
        return 0;
    len = pkt->len < cap ? pkt->len : cap;
    memcpy(dst, pkt->data, (size_t)len);
    ring_drop(ring);
    return len;
}

static int slot_bind(struct usb_hci *usb, int index, uint8_t endpoint)
{
    struct usb_fs_open open_req;

    memset(&open_req, 0, sizeof open_req);
    open_req.ep_index = (uint8_t)index;
    open_req.ep_no = endpoint;
    open_req.max_bufsize = HCI_PKT_MAX;
    open_req.max_frames = 1;
    if (ioctl(usb->fd, USB_FS_OPEN, &open_req) < 0)
        return 0;
    usb->slots[index].open = 1;
    usb->slots[index].bufp = usb->slots[index].buf;
    usb->fsep[index].ppBuffer = &usb->slots[index].bufp;
    usb->fsep[index].pLength = &usb->slots[index].len;
    usb->fsep[index].nFrames = 1;
    return 1;
}

static int slot_go(struct usb_hci *usb, int index, uint32_t len, uint16_t flags)
{
    struct usb_fs_start start;
    struct slot *slot = &usb->slots[index];

    if (!slot->open || slot->busy)
        return 0;
    slot->len = len;
    usb->fsep[index].nFrames = 1;
    usb->fsep[index].aFrames = 0;
    usb->fsep[index].flags = flags;
    usb->fsep[index].timeout = USB_FS_TIMEOUT_NONE;
    usb->fsep[index].status = 0;
    start.ep_index = (uint8_t)index;
    if (ioctl(usb->fd, USB_FS_START, &start) < 0) {
        if (errno == ENXIO || errno == ENODEV)
            usb->dead = 1;
        return 0;
    }
    slot->busy = 1;
    return 1;
}

static void slot_abort(struct usb_hci *usb, int index)
{
    struct usb_fs_stop stop;

    if (!usb->slots[index].busy)
        return;
    stop.ep_index = (uint8_t)index;
    (void)ioctl(usb->fd, USB_FS_STOP, &stop);
    usb->slots[index].busy = 0;
}

enum { SHARE_EVT = 4, SHARE_ACL = 2, BTA_FULL_MS = 8000 };

static long s_full_until;
static int s_hint_streaming;
static int s_hint_connecting;
static int s_hint_sticky;
static int s_mode_evt_reads = -1;
static int s_mode_acl_reads = -1;
static long s_yield_until;
static int s_yielding;

void hci_usb_hint(int streaming, int connecting, int sticky)
{
    s_hint_streaming = streaming;
    s_hint_connecting = connecting;
    s_hint_sticky = sticky;
}

static void want_counts(const struct usb_hci *usb, int *event_reads, int *acl_reads)
{
    int full;

    if (usb->external) {
        *event_reads = READS_EVT;
        *acl_reads = READS_ACL;
        return;
    }
    full = now_ms() < s_full_until;
    if (now_ms() < s_yield_until) {
        *event_reads = 0;
        *acl_reads = 0;
        return;
    }
    *event_reads = (full || s_hint_connecting || s_hint_sticky) ? READS_EVT : SHARE_EVT;
    *acl_reads = (full || s_hint_connecting) ? READS_ACL : (s_hint_streaming ? SHARE_ACL : 0);
}

static int slot_wanted(const struct usb_hci *usb, int index)
{
    int event_reads, acl_reads;

    want_counts(usb, &event_reads, &acl_reads);
    if (index >= SLOT_EVT0 && index < SLOT_ACL0)
        return index - SLOT_EVT0 < event_reads;
    if (index >= SLOT_ACL0 && index < SLOT_OUT)
        return index - SLOT_ACL0 < acl_reads;
    return 1;
}

static void arm_read(struct usb_hci *usb, int index)
{
    if (!usb->external && !slot_wanted(usb, index))
        return;
    (void)slot_go(usb, index, HCI_PKT_MAX, USB_FS_FLAG_SINGLE_SHORT_OK);
}

static void share_step(struct usb_hci *usb)
{
    int event_reads, acl_reads, index;

    if (usb->external)
        return;
    want_counts(usb, &event_reads, &acl_reads);
    if (event_reads == s_mode_evt_reads && acl_reads == s_mode_acl_reads)
        return;
    s_mode_evt_reads = event_reads;
    s_mode_acl_reads = acl_reads;
    for (index = SLOT_EVT0; index < SLOT_OUT; index++)
        if (usb->slots[index].busy && !slot_wanted(usb, index))
            slot_abort(usb, index);
}

static void tx_kick(struct usb_hci *usb)
{
    const struct pkt *pkt;
    struct slot *writer = &usb->slots[usb->tx_slot];

    if (writer->busy || !(pkt = ring_peek(&usb->tx_ring)))
        return;
    memcpy(writer->buf, pkt->data, pkt->len);
    if (slot_go(usb, usb->tx_slot, pkt->len, USB_FS_FLAG_FORCE_SHORT))
        usb->tx_since = now_ms();
}

static void tx_primary(struct usb_hci *usb)
{
    if (usb->tx_slot == SLOT_OUT)
        return;
    slot_abort(usb, SLOT_SPARE);
    usb->tx_slot = SLOT_OUT;
    tx_kick(usb);
}

static void tx_watchdog(struct usb_hci *usb)
{
    if (bta_txpath_check(&usb->txpath, now_ms())) {
        tx_primary(usb);
        return;
    }
    if (!usb->slots[usb->tx_slot].busy)
        return;
    if (now_ms() - usb->tx_since < STALL_SWITCH_MS)
        return;
    if (usb->tx_slot != SLOT_OUT)
        return;
    if (!bta_txpath_stall(&usb->txpath, usb->slots[SLOT_SPARE].open, now_ms()))
        return;
    slot_abort(usb, SLOT_OUT);
    usb->tx_slot = SLOT_SPARE;
    tx_kick(usb);
}

static int reap(struct usb_hci *usb)
{
    struct usb_fs_complete complete;
    int got = 0;

    for (;;) {
        int index, status;
        struct slot *slot;

        memset(&complete, 0, sizeof complete);
        if (ioctl(usb->fd, USB_FS_COMPLETE, &complete) < 0) {
            if (errno == ENXIO || errno == ENODEV)
                usb->dead = 1;
            break;
        }
        index = complete.ep_index;
        if (index >= SLOT_COUNT)
            continue;
        slot = &usb->slots[index];
        slot->busy = 0;
        status = usb->fsep[index].status;

        if (index >= SLOT_EVT0 && index < SLOT_ACL0) {
            if (!status && slot->len >= 2) {
                int disconnected = bta_evt_disc_handle(slot->buf, (int)slot->len);

                if (bta_evt_is_nocp(slot->buf, (int)slot->len))
                    bta_txpath_nocp(&usb->txpath);
                if (disconnected >= 0) {
                    (void)ring_drop_handle(&usb->tx_ring, disconnected,
                                           usb->slots[usb->tx_slot].busy);
                    if (bta_txpath_disc(&usb->txpath))
                        tx_primary(usb);
                    else
                        tx_kick(usb);
                }
                acl_track_event(slot->buf, (int)slot->len, now_ms());
                if (slot->buf[0] == 0x04 && slot->len >= 12 && s_creq_count < CREQ_MAX)
                    memcpy(s_creq[s_creq_count++], slot->buf, 12);
                ring_put(&usb->evt_ring, slot->buf, (int)slot->len);
                got = 1;
            }
            if (!s_yielding)
                arm_read(usb, index);
        } else if (index >= SLOT_ACL0 && index < SLOT_OUT) {
            if (!status && slot->len >= 4) {
                ring_put(&usb->acl_ring, slot->buf, (int)slot->len);
                got = 1;
            }
            if (!s_yielding)
                arm_read(usb, index);
        } else if (index == usb->tx_slot) {
            if (!status)
                bta_txpath_sent(&usb->txpath);
            ring_drop(&usb->tx_ring);
            tx_kick(usb);
        }
    }
    return got;
}

static int op_next_event(void *self, unsigned char *dst, int cap)
{
    return ring_take(&((struct usb_hci *)self)->evt_ring, dst, cap);
}

static int op_next_acl(void *self, unsigned char *dst, int cap)
{
    return ring_take(&((struct usb_hci *)self)->acl_ring, dst, cap);
}

static const hci_ops usb_ops;

static void creq_flush(struct usb_hci *usb)
{
    static int flushing;
    hci_t client;
    int i, count = s_creq_count;

    if (!hci_usb_conn_req_hook || flushing)
        return;
    client.ctx = usb;
    client.ops = &usb_ops;
    flushing = 1;
    s_creq_count = 0;
    for (i = 0; i < count; i++)
        hci_usb_conn_req_hook(client, s_creq[i], 12);
    hci_usb_conn_req_hook(client, NULL, 0);
    flushing = 0;
}

void hci_usb_yield(int ms)
{
    long until;

    if (s_open && s_open->external)
        return;
    until = now_ms() + (ms > 0 ? ms : 0);
    if (until > s_yield_until)
        s_yield_until = until;
}

static int yield_step(struct usb_hci *usb)
{
    int index;

    if (usb->external)
        return 0;
    if (now_ms() < s_yield_until) {
        if (!s_yielding) {
            s_yielding = 1;
            for (index = SLOT_EVT0; index < SLOT_OUT; index++)
                slot_abort(usb, index);
            (void)reap(usb);
        }
        return 1;
    }
    if (s_yielding) {
        s_yielding = 0;
        for (index = SLOT_EVT0; index < SLOT_OUT; index++)
            if (usb->slots[index].open && !usb->slots[index].busy)
                arm_read(usb, index);
    }
    return 0;
}

static int op_pump(void *self, int wait_ms)
{
    struct usb_hci *usb = self;
    long until = now_ms() + (wait_ms > 0 ? wait_ms : 0);

    if (usb->dead)
        return -1;
    if (bta_stop_requested())
        return -1;
    share_step(usb);
    while (yield_step(usb)) {
        long left;

        (void)reap(usb);
        if (usb->dead)
            return -1;
        if (usb->evt_ring.count || usb->acl_ring.count)
            return 1;
        left = until - now_ms();
        if (left <= 0)
            return 0;
        usleep((useconds_t)(left > 50 ? 50 : left) * 1000);
        if (bta_stop_requested())
            return -1;
    }
    for (;;) {
        struct pollfd pfd;
        long left;
        int got = reap(usb), index;

        creq_flush(usb);
        share_step(usb);
        if (!usb->external && (s_yielding || now_ms() < s_yield_until))
            return got || usb->evt_ring.count || usb->acl_ring.count;
        for (index = SLOT_EVT0; index < SLOT_OUT; index++)
            if (usb->slots[index].open && !usb->slots[index].busy)
                arm_read(usb, index);
        tx_watchdog(usb);
        tx_kick(usb);
        if (usb->dead)
            return -1;
        if (got || usb->evt_ring.count || usb->acl_ring.count)
            return 1;
        left = until - now_ms();
        if (left <= 0)
            return 0;
        if (left > 50)
            left = 50;
        pfd.fd = usb->fd;
        pfd.events = POLLIN | POLLOUT | POLLRDNORM;
        pfd.revents = 0;
        if (poll(&pfd, 1, (int)left) < 0 && errno != EINTR) {
            usb->dead = 1;
            return -1;
        }
        if (pfd.revents & (POLLHUP | POLLERR | POLLNVAL)) {
            usb->dead = 1;
            return -1;
        }
    }
}

static int op_cmd(void *self, unsigned op, const void *args, int nargs)
{
    struct usb_hci *usb = self;
    unsigned char packet[3 + 255];
    struct usb_ctl_request request;

    if (usb->dead || nargs < 0 || nargs > 255)
        return 0;
    s_full_until = now_ms() + BTA_FULL_MS;
    put16(packet, op);
    packet[2] = (unsigned char)nargs;
    if (nargs)
        memcpy(packet + 3, args, (size_t)nargs);
    memset(&request, 0, sizeof request);
    {
        unsigned char *setup = (unsigned char *)&request.ucr_request;

        setup[0] = UT_WRITE_CLASS_DEVICE;
        put16(setup + 4, (unsigned)usb->ifc.number);
        put16(setup + 6, (unsigned)(3 + nargs));
    }
    request.ucr_data = packet;
    if (ioctl(usb->fd, USB_DO_REQUEST, &request) < 0) {
        int error = errno;

        if (op == OP_DISCONNECT && (error == EIO || error == ETIMEDOUT))
            return 1;
        if (error == ENXIO || error == ENODEV || error == EIO)
            usb->dead = 1;
        return 0;
    }
    return 1;
}

static int op_acl_send(void *self, const unsigned char *frame, int nbytes)
{
    struct usb_hci *usb = self;

    if (usb->dead || !frame || nbytes < 4 || nbytes > HCI_PKT_MAX)
        return 0;
    ring_put(&usb->tx_ring, frame, nbytes);
    tx_kick(usb);
    return 1;
}

static void op_close(void *self)
{
    struct usb_hci *usb = self;
    struct usb_fs_uninit uninit;
    int index;

    if (!usb)
        return;
    if (s_open == usb) {
        s_open = NULL;
        s_creq_count = 0;
        s_mode_evt_reads = -1;
        s_mode_acl_reads = -1;
        s_yielding = 0;
    }
    if (!usb->external)
        s_settle_usb_ms = 750;
    hci_scan_pause_enable(0);
    hci_set_mediatek(0);
    s_chip_vid = s_chip_pid = -1;
    if (usb->fd >= 0) {
        for (index = 0; index < SLOT_COUNT; index++) {
            struct usb_fs_close close_req;

            slot_abort(usb, index);
            if (!usb->slots[index].open)
                continue;
            close_req.ep_index = (uint8_t)index;
            (void)ioctl(usb->fd, USB_FS_CLOSE, &close_req);
        }
        memset(&uninit, 0, sizeof uninit);
        (void)ioctl(usb->fd, USB_FS_UNINIT, &uninit);
        close(usb->fd);
    }
    free(usb);
}

static const hci_ops usb_ops = {
    .next_acl   = op_next_acl,
    .next_event = op_next_event,
    .pump       = op_pump,
    .cmd        = op_cmd,
    .acl_send   = op_acl_send,
    .close      = op_close,
};

static int read_config(int fd, uint8_t *buf, int cap)
{
    struct usb_gen_descriptor descriptor;

    memset(&descriptor, 0, sizeof descriptor);
    descriptor.ugd_data = buf;
    descriptor.ugd_maxlen = (uint16_t)cap;
    descriptor.ugd_config_index = 0;
    if (ioctl(fd, USB_GET_FULL_DESC, &descriptor) < 0)
        return 0;
    if (descriptor.ugd_actlen > cap)
        return cap;
    return descriptor.ugd_actlen;
}

static int pick_endpoints(int fd, struct usbhci_iface *iface, int external)
{
    static uint8_t config[1024];
    struct usbhci_iface found[USBHCI_MAX_IFACES];
    int len = read_config(fd, config, (int)sizeof config);
    int count = len > 0 ? usbhci_scan(config, len, found) : 0;

    memset(iface, 0, sizeof *iface);
    if (count > 0)
        *iface = found[0];
    if (!iface->evt_ep) {
        iface->evt_ep = external ? EXT_EVT_EP : DEF_EVT_EP;
        iface->evt_mps = DEF_MPS;
    }
    if (!iface->in_ep) {
        iface->in_ep = external ? EXT_ACLIN_EP : DEF_ACLIN_EP;
        iface->in_mps = DEF_MPS;
    }
    if (!iface->out_ep) {
        iface->out_ep = external ? EXT_ACLOUT_EP : DEF_ACLOUT_EP;
        iface->out_mps = DEF_MPS;
    }
    if (!iface->evt_mps)
        iface->evt_mps = DEF_MPS;
    if (!iface->in_mps)
        iface->in_mps = DEF_MPS;
    if (!iface->out_mps)
        iface->out_mps = DEF_MPS;
    return len > 0 ? count : -1;
}

static int bt_by_device(int fd, int vid)
{
    struct usb_device_descriptor descriptor;

    memset(&descriptor, 0, sizeof descriptor);
    if (ioctl(fd, USB_GET_DEVICE_DESC, &descriptor) == 0 && descriptor.bDeviceClass == 0xE0)
        return 1;
    return btchip_vendor(vid) != NULL;
}

int hci_usb_chip(int *vid, int *pid)
{
    if (vid)
        *vid = s_chip_vid;
    if (pid)
        *pid = s_chip_pid;
    return s_chip_vid >= 0;
}

static void device_id(int fd, char *out, size_t cap, int *vid, int *pid)
{
    struct usb_device_descriptor descriptor;
    struct usb_device_info info;
    int len = 0;

    memset(&descriptor, 0, sizeof descriptor);
    memset(&info, 0, sizeof info);
    if (vid)
        *vid = -1;
    if (pid)
        *pid = -1;
    if (ioctl(fd, USB_GET_DEVICE_DESC, &descriptor) == 0) {
        len = snprintf(out, cap, "%04x:%04x class %02x", UGETW(descriptor.idVendor),
                       UGETW(descriptor.idProduct), descriptor.bDeviceClass);
        if (vid)
            *vid = UGETW(descriptor.idVendor);
        if (pid)
            *pid = UGETW(descriptor.idProduct);
    } else {
        len = snprintf(out, cap, "????:???? (device descriptor errno %d)", errno);
    }
    if (len > 0 && (size_t)len < cap && ioctl(fd, USB_GET_DEVICEINFO, &info) == 0)
        snprintf(out + len, cap - (size_t)len, " \"%.40s\" by \"%.40s\"",
                 info.udi_product, info.udi_vendor);
}

static int try_node(struct usb_hci *usb, const char *path, int external)
{
    struct usb_fs_init init;
    char id[128], chip[64];
    int index, vid, pid, mediatek, interface_count, initialized = 0, error;

    usb->fd = open(path, O_RDWR);
    if (usb->fd < 0)
        return 0;
    usb->external = external;
    snprintf(usb->node, sizeof usb->node, "%s", path);
    device_id(usb->fd, id, sizeof id, &vid, &pid);
    if (vid == 0x054c && (pid == 0x0ce6 || pid == 0x0ecc)) {
        close(usb->fd);
        usb->fd = -1;
        return 0;
    }
    interface_count = pick_endpoints(usb->fd, &usb->ifc, external);
    if (interface_count == 0 || (interface_count < 0 && !bt_by_device(usb->fd, vid))) {
        close(usb->fd);
        usb->fd = -1;
        return 0;
    }
    mediatek = btchip_profile(vid, btchip_get_override()) == BTCHIP_PROFILE_MEDIATEK;
    if (mediatek)
        usbhci_pair_out_with_in(&usb->ifc);
    memset(&init, 0, sizeof init);
    init.pEndpoints = usb->fsep;
    init.ep_index_max = SLOT_COUNT;
    if (ioctl(usb->fd, USB_FS_INIT, &init) < 0)
        goto fail;
    initialized = 1;
    for (index = 0; index < READS_EVT; index++)
        if (!slot_bind(usb, SLOT_EVT0 + index, usb->ifc.evt_ep))
            goto fail;
    for (index = 0; index < READS_ACL; index++)
        if (!slot_bind(usb, SLOT_ACL0 + index, usb->ifc.in_ep))
            goto fail;
    if (!slot_bind(usb, SLOT_OUT, usb->ifc.out_ep))
        goto fail;
    if (usb->ifc.spare_out_ep)
        (void)slot_bind(usb, SLOT_SPARE, usb->ifc.spare_out_ep);
    for (index = SLOT_EVT0; index < SLOT_OUT; index++)
        arm_read(usb, index);
    usb->tx_slot = SLOT_OUT;
    bta_txpath_init(&usb->txpath);
    hci_scan_pause_enable(mediatek && !external);
    hci_set_mediatek(mediatek);
    diag_set("bt controller", "%s %s%s; HCI iface %d evt 0x%02x in 0x%02x out 0x%02x",
             path, id, external ? " (USB adapter)" : " (console chip)",
             usb->ifc.number, usb->ifc.evt_ep, usb->ifc.in_ep, usb->ifc.out_ep);
    s_chip_vid = vid;
    s_chip_pid = pid;
    btchip_describe(vid, pid, chip, (int)sizeof chip);
    diag_set("bt chip", "%s", chip[0] ? chip : "unknown (no device descriptor)");
    return 1;
fail:
    error = errno;
    diag_set("bt controller", "%s %s unusable (errno %d)", path, id, error);
    for (index = 0; index < SLOT_COUNT; index++) {
        struct usb_fs_close close_req;

        if (!usb->slots[index].open)
            continue;
        close_req.ep_index = (uint8_t)index;
        (void)ioctl(usb->fd, USB_FS_CLOSE, &close_req);
    }
    if (initialized) {
        struct usb_fs_uninit uninit;

        memset(&uninit, 0, sizeof uninit);
        (void)ioctl(usb->fd, USB_FS_UNINIT, &uninit);
    }
    close(usb->fd);
    usb->fd = -1;
    memset(usb->slots, 0, sizeof usb->slots);
    memset(usb->fsep, 0, sizeof usb->fsep);
    return (error == ENOMEM || error == EBUSY) ? -1 : 0;
}

#define HCI_BUSY_RETRY_MS 8000
#define BTA_INTERNAL_NODE "/dev/ugen0.2"
#define HCI_MAX_NODES     24

static int list_ugen(char names[][32], int max);

enum {
    SEL_AUTO     = BTA_SEL_AUTO,
    SEL_INTERNAL = BTA_SEL_INTERNAL,
    SEL_USB      = BTA_SEL_USB,
    SEL_NODE     = BTA_SEL_NODE,
};

static int is_internal_node(const char *path)
{
    return strcmp(path, BTA_INTERNAL_NODE) == 0;
}

static int is_root_hub(const char *path)
{
    size_t len = strlen(path);

    return len >= 2 && path[len - 2] == '.' && path[len - 1] == '1';
}

static void settle_usb_if_needed(void)
{
    int ms = s_settle_usb_ms;

    if (ms <= 0)
        return;
    s_settle_usb_ms = 0;
    usleep(ms * 1000);
}

static void sort_nodes(char names[][32], int count)
{
    int i, j;

    for (i = 1; i < count; i++)
        for (j = i; j > 0 && strcmp(names[j - 1], names[j]) > 0; j--) {
            char tmp[32];

            memcpy(tmp, names[j], sizeof tmp);
            memcpy(names[j], names[j - 1], sizeof tmp);
            memcpy(names[j - 1], tmp, sizeof tmp);
        }
}

int hci_usb_open(hci_t *out)
{
    static const char *const fallback_nodes[] = {
        "/dev/ugen0.3", "/dev/ugen0.4", "/dev/ugen1.2", "/dev/ugen1.3",
        "/dev/ugen1.4", "/dev/ugen2.2", "/dev/ugen2.3",
    };
    char choice[32] = "";
    int selection = bta_adapter_selection(choice, (int)sizeof choice);
    struct usb_hci *usb;
    long deadline = now_ms() + HCI_BUSY_RETRY_MS;
    int attempts = 0;

    if (!out)
        return 0;
    memset(out, 0, sizeof *out);
    usb = calloc(1, sizeof *usb);
    if (!usb)
        return 0;
    usb->fd = -1;
    for (;;) {
        int busy = 0, found = 0;

        if (selection == SEL_INTERNAL) {
            int result = try_node(usb, BTA_INTERNAL_NODE, 0);
            if (result == 1)
                found = 1;
            else if (result < 0)
                busy = 1;
        } else if (selection == SEL_NODE) {
            int result;
            settle_usb_if_needed();
            result = try_node(usb, choice, !is_internal_node(choice));
            if (result == 1)
                found = 1;
            else if (result < 0)
                busy = 1;
        } else {
            char names[HCI_MAX_NODES][32];
            struct hci_usb_adapter adapters[HCI_MAX_NODES];
            int node_count, adapter_count, index;

            settle_usb_if_needed();
            adapter_count = hci_usb_list_adapters(adapters, HCI_MAX_NODES);
            for (index = 0; index < adapter_count; index++) {
                int result;
                if (adapters[index].internal)
                    continue;
                result = try_node(usb, adapters[index].path, 1);
                if (result == 1) {
                    found = 1;
                    break;
                }
                if (result < 0) {
                    busy = 1;
                    continue;
                }
            }
            if (!found) {
                node_count = list_ugen(names, HCI_MAX_NODES);
                if (!node_count) {
                    for (index = 0;
                         index < (int)(sizeof fallback_nodes / sizeof fallback_nodes[0]) &&
                         node_count < HCI_MAX_NODES;
                         index++)
                        snprintf(names[node_count++], sizeof names[0], "%s", fallback_nodes[index]);
                }
                sort_nodes(names, node_count);
                for (index = 0; index < node_count; index++) {
                    int result;
                    if (is_internal_node(names[index]) || is_root_hub(names[index]))
                        continue;
                    result = try_node(usb, names[index], 1);
                    if (result == 1) {
                        found = 1;
                        break;
                    }
                    if (result < 0) {
                        busy = 1;
                        continue;
                    }
                }
            }
            if (!found && !busy && selection == SEL_AUTO) {
                int result = try_node(usb, BTA_INTERNAL_NODE, 0);
                if (result == 1)
                    found = 1;
                else if (result < 0)
                    busy = 1;
            }
        }
        if (found) {
            out->ctx = usb;
            out->ops = &usb_ops;
            s_open = usb;
            return 1;
        }
        if (!busy || now_ms() >= deadline || bta_stop_requested())
            break;
        attempts++;
        usleep(500 * 1000);
    }
    free(usb);
    diag_set("bt controller", selection == SEL_INTERNAL || (selection == SEL_AUTO && !attempts)
             ? "NOT FOUND: the console Bluetooth controller could not be opened"
             : "NOT FOUND: no usable Bluetooth USB adapter or console controller");
    return 0;
}

int hci_usb_is_external(void)
{
    return s_open ? s_open->external : 0;
}

const char *hci_usb_node(void)
{
    return s_open ? s_open->node : "";
}

static void survey_one(const char *path, int *count)
{
    static uint8_t config[1024];
    char id[128], desc[DIAG_VAL_MAX - 160], key[40];
    struct usb_gen_descriptor descriptor;
    int fd = open(path, O_RDONLY), len;

    if (fd < 0)
        fd = open(path, O_RDWR);
    snprintf(key, sizeof key, "usb %s", path);
    if (fd < 0) {
        diag_set(key, "cannot open (errno %d)", errno);
        (*count)++;
        return;
    }
    device_id(fd, id, sizeof id, NULL, NULL);
    memset(&descriptor, 0, sizeof descriptor);
    descriptor.ugd_data = config;
    descriptor.ugd_maxlen = (uint16_t)sizeof config;
    descriptor.ugd_config_index = 0xFF;
    len = ioctl(fd, USB_GET_FULL_DESC, &descriptor) == 0 ? descriptor.ugd_actlen : 0;
    if (len > (int)sizeof config)
        len = (int)sizeof config;
    if (len > 0)
        usbhci_describe(config, len, desc, sizeof desc);
    else
        snprintf(desc, sizeof desc, "configuration descriptor unavailable (errno %d)", errno);
    close(fd);
    diag_set(key, "%s: %s", id, desc);
    (*count)++;
}

typedef DIR *(*opendir_fn)(const char *);
typedef struct dirent *(*readdir_fn)(DIR *);
typedef int (*closedir_fn)(DIR *);

static intptr_t libc_sym(const char *name)
{
    static const char *const libs[] = { "libSceLibcInternal.sprx", "libc.sprx" };
    size_t i;

    for (i = 0; i < sizeof libs / sizeof libs[0]; i++) {
        uint32_t handle = 0;
        intptr_t addr;

        if (kernel_dynlib_handle(-1, libs[i], &handle) != 0 || !handle)
            continue;
        addr = kernel_dynlib_dlsym(-1, handle, name);
        if (addr)
            return addr;
    }
    return 0;
}

static int list_ugen(char names[][32], int max)
{
    opendir_fn open_dir = (opendir_fn)libc_sym("opendir");
    readdir_fn read_dir = (readdir_fn)libc_sym("readdir");
    closedir_fn close_dir = (closedir_fn)libc_sym("closedir");
    struct dirent *entry;
    DIR *dir;
    int count = 0;

    if (!open_dir || !read_dir || !close_dir)
        return 0;
    dir = open_dir("/dev");
    if (!dir)
        return 0;
    while ((entry = read_dir(dir)) && count < max)
        if (!strncmp(entry->d_name, "ugen", 4))
            snprintf(names[count++], 32, "/dev/%.24s", entry->d_name);
    close_dir(dir);
    return count;
}

static int is_usb_hub_fd(int fd)
{
    struct usb_device_descriptor descriptor;

    memset(&descriptor, 0, sizeof descriptor);
    if (ioctl(fd, USB_GET_DEVICE_DESC, &descriptor) != 0)
        return 0;
    return descriptor.bDeviceClass == 0x09;
}

static int probe_bt_adapter(const char *path, int *vid, int *pid)
{
    static uint8_t config[1024];
    struct usbhci_iface found[USBHCI_MAX_IFACES];
    char id[128];
    int fd, len, count, v = -1, p = -1;

    if (vid)
        *vid = -1;
    if (pid)
        *pid = -1;
    if (s_open && s_open->node[0] && strcmp(s_open->node, path) == 0 && s_chip_vid >= 0) {
        if (vid)
            *vid = s_chip_vid;
        if (pid)
            *pid = s_chip_pid;
        return 1;
    }
    fd = open(path, O_RDONLY);
    if (fd < 0)
        fd = open(path, O_RDWR);
    if (fd < 0)
        return 0;
    device_id(fd, id, sizeof id, &v, &p);
    if (vid)
        *vid = v;
    if (pid)
        *pid = p;
    if (v == 0x054c && (p == 0x0ce6 || p == 0x0ecc)) {
        close(fd);
        return 0;
    }
    len = read_config(fd, config, (int)sizeof config);
    count = len > 0 ? usbhci_scan(config, len, found) : 0;
    if (is_usb_hub_fd(fd) && count <= 0) {
        close(fd);
        return 0;
    }
    if (count > 0) {
        close(fd);
        return 1;
    }
    if (len <= 0 && bt_by_device(fd, v)) {
        close(fd);
        return 1;
    }
    close(fd);
    return 0;
}

static void adapter_base_label(struct hci_usb_adapter *adapter)
{
    const char *vendor;

    if (adapter->internal) {
        snprintf(adapter->label, sizeof adapter->label, "Console chip");
        return;
    }
    vendor = btchip_vendor(adapter->vid);
    if (vendor)
        snprintf(adapter->label, sizeof adapter->label, "%s", vendor);
    else
        snprintf(adapter->label, sizeof adapter->label, "USB HCI");
}

static void adapter_dedupe_labels(struct hci_usb_adapter *adapters, int count)
{
    char base[HCI_MAX_NODES][24];
    int i, j, total, order;

    for (i = 0; i < count; i++) {
        adapter_base_label(&adapters[i]);
        snprintf(base[i], sizeof base[i], "%s", adapters[i].label);
    }
    for (i = 0; i < count; i++) {
        if (adapters[i].internal)
            continue;
        total = 0;
        order = 0;
        for (j = 0; j < count; j++) {
            if (adapters[j].internal)
                continue;
            if (strcmp(base[j], base[i]))
                continue;
            total++;
            if (j <= i)
                order++;
        }
        if (total > 1 && order > 1)
            snprintf(adapters[i].label, sizeof adapters[i].label, "%s %d", base[i], order);
    }
}

int hci_usb_list_nodes(char names[][32], int max)
{
    char all[HCI_MAX_NODES][32];
    int count = list_ugen(all, HCI_MAX_NODES), i, written = 0;

    if (!count) {
        static const char *const fallback_nodes[] = {
            "/dev/ugen0.2", "/dev/ugen0.3", "/dev/ugen1.2", "/dev/ugen1.3",
            "/dev/ugen2.2", "/dev/ugen2.3",
        };

        for (i = 0;
             i < (int)(sizeof fallback_nodes / sizeof fallback_nodes[0]) && count < HCI_MAX_NODES;
             i++)
            snprintf(all[count++], sizeof all[0], "%s", fallback_nodes[i]);
    }
    sort_nodes(all, count);
    for (i = 0; i < count && written < max; i++) {
        if (is_root_hub(all[i]))
            continue;
        snprintf(names[written++], 32, "%s", all[i]);
    }
    return written;
}

int hci_usb_list_adapters(struct hci_usb_adapter *out, int max)
{
    char all[HCI_MAX_NODES][32];
    int count = list_ugen(all, HCI_MAX_NODES), i, written = 0;

    if (!out || max < 1)
        return 0;
    if (!count) {
        static const char *const fallback_nodes[] = {
            "/dev/ugen0.2", "/dev/ugen0.3", "/dev/ugen1.2", "/dev/ugen1.3",
            "/dev/ugen2.2", "/dev/ugen2.3",
        };

        for (i = 0;
             i < (int)(sizeof fallback_nodes / sizeof fallback_nodes[0]) && count < HCI_MAX_NODES;
             i++)
            snprintf(all[count++], sizeof all[0], "%s", fallback_nodes[i]);
    }
    sort_nodes(all, count);
    for (i = 0; i < count && written < max; i++) {
        int vid = -1, pid = -1;

        if (is_root_hub(all[i]))
            continue;
        if (!probe_bt_adapter(all[i], &vid, &pid))
            continue;
        memset(&out[written], 0, sizeof out[written]);
        snprintf(out[written].path, sizeof out[written].path, "%s", all[i]);
        out[written].vid = vid;
        out[written].pid = pid;
        out[written].internal = is_internal_node(all[i]);
        written++;
    }
    adapter_dedupe_labels(out, written);
    return written;
}

int hci_usb_survey(void)
{
    static const char *const fallback_nodes[] = {
        "/dev/ugen0.1", "/dev/ugen0.2", "/dev/ugen0.3", "/dev/ugen1.1", "/dev/ugen1.2",
    };
    char names[HCI_MAX_NODES][32];
    int count = list_ugen(names, HCI_MAX_NODES), surveyed = 0, i;

    if (!count) {
        for (i = 0; i < (int)(sizeof fallback_nodes / sizeof fallback_nodes[0]); i++)
            snprintf(names[count++], sizeof names[0], "%s", fallback_nodes[i]);
    }
    sort_nodes(names, count);
    for (i = 0; i < count; i++)
        survey_one(names[i], &surveyed);
    diag_set("usb devices", "%d ugen node(s)", surveyed);
    return surveyed;
}
