/* Bluetooth audio for AniketosHEN.
 * Ported from HearBridge-PS5 (https://github.com/X-F1REBALL-X/HearBridge-PS5),
 * Copyright (C) 2026 X-F1REBALL-X, licensed under GPL-3.0-or-later. */
#include "btlink.h"
#include "blocklist.h"
#include "acl_track.h"
#include "acl_pool.h"
#include "avrcp.h"
#include "hfp.h"
#include "sdp_server.h"
#include "hci_cmd.h"
#include "util.h"
#include "rate.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#ifndef BTLINK_LQ_POLL_MS
#define BTLINK_LQ_POLL_MS 10000
#endif

enum {
    L2SIG_REJECT = 0x01, L2SIG_CONN_REQ, L2SIG_CONN_RSP,
    L2SIG_CFG_REQ, L2SIG_CFG_RSP, L2SIG_DISC_REQ, L2SIG_DISC_RSP,
    L2SIG_ECHO_REQ, L2SIG_ECHO_RSP, L2SIG_INFO_REQ, L2SIG_INFO_RSP
};

#define T_CHAN_CONNECT      4000
#define T_CHAN_CONNECT_AV  10000
#define T_CHAN_PENDING     20000
#define T_CFG_TIMEOUT       8000
#define T_CFG_TIMEOUT_MEDIA 16000
#define T_CFG_RESEND        1000
#define T_CFG_DEFER_MS        40
#define CFG_TRIES             10
#define T_CFG_RESEND_MTK    4000
#define T_CFG_ASSUME_MTK    4000
#define T_CFG_NUDGE         2000
#define T_CFG_NUDGE_MTK     4000
#define T_REBIND_SETTLE      300
#define REBIND_MAX             2
#define CFG_OPT_MAX           16
#define HFP_CLOSE_WAIT_MS    600
#define DISC_RSP_WAIT_MS    1000

typedef enum {
    CH_CLOSED = 0,
    CH_CONNECTING,
    CH_CONFIG,
    CH_OPEN
} chan_state;

typedef struct {
    chan_state st;
    unsigned psm;
    unsigned scid, dcid;
    int inbound;
    int cfg_ours_ok, cfg_theirs_ok, cfg_tries;
    int cfg_want_mtu;
    unsigned cfg_mtu;
    unsigned peer_mtu;
    int cfg_deferred;
    int cfg_nudged;
    unsigned char cfg_id;
    unsigned cfg_sent_mtu;
    int cfg_answered;
    int reconf_wait;
    int reconf_n;
    long rebind_at;
    long t_state, t_cfg;
    btlink_rx_fn rx;
    void *rx_ud;
    unsigned char *wait_buf;
    int wait_max, wait_len, wait_armed;
    int pending_cfg;
    unsigned char pending_cfg_id;
    unsigned char pending_cfg_opt[CFG_OPT_MAX];
    int pending_cfg_optlen;
    int conn_pending;
} chan;

#define ACL_RESERVE     1
#define TXQ_MAX         72
#define MEDIA_Q_MAX     64
#define MEDIA_Q_DEFAULT 40

typedef struct {
    uint16_t len;
    unsigned char media;
    long due;
    unsigned char d[HCI_PKT_MAX];
} txq_item;

struct btlink {
    hci_t hci;
    avrcp_state avrcp;
    hfp_state hfp;
    unsigned hfp_scid;
    unsigned avrcp_scid;
    unsigned in_rx_psm;
    btlink_rx_fn in_rx;
    void *in_rx_ud;
    struct { unsigned scid; int len; unsigned char d[160]; } early[6];
    int n_early;
    long cfg_timeout_ms;
    int connected;
    unsigned handle;
    unsigned char addr[6];
    int auth_sent, auth_ok, enc_sent, enc_on;
    long t_conn;
    unsigned char link_key[16];
    unsigned char key_type;
    int have_key;
    int fresh_pair;
    char name[64];
    unsigned acl_mtu;
    acl_pool pool;
    txq_item txq[TXQ_MAX];
    int txq_head, txq_n, txq_media;
    int tx_is_media;
    int media_cap;
    long media_dur_ms;
    long media_clock;
    long cur_due;
    unsigned char sig_id;
    chan ch[BTLINK_CHAN_MAX];
    unsigned next_scid;
    unsigned char rx[BTLINK_RX_MAX];
    int rx_len, rx_need;
    int dead;
    int rssi;
    int lq;
    long lq_next;
    int lq_turn;
    int retry_create;
    int create_retries;
    int purge_fail;
    int disc_wait;
    unsigned pending_disc;
    int pending_disc_done;
    int need_drop;
    int cc_fail;
    int acc_n, acc_got;
    int acc_dropped;
    unsigned char acc_addr[8][6], acc_key[8][16], acc_kt[8];
    int info_done;
    unsigned char info_wait_id;
    int info_got;
};

static int s_connect_fail;

static unsigned char s_acc_peri_addr[6];
static int s_acc_peri;
static int s_disc_reason;

static unsigned s_last_acl_handle;

static int s_paging;
static unsigned char s_page_addr[6];
static int s_pt_orig = -1;
static unsigned s_last_acl_epoch;

static void last_handle_check(void)
{
    if (s_last_acl_handle && acl_track_handle_epoch(s_last_acl_handle) != s_last_acl_epoch) {
        s_last_acl_handle = 0;
    }
}
static int s_close_confirmed = -1;

static int same_addr(const unsigned char a[6], const unsigned char b[6])
{
    return memcmp(a, b, 6) == 0;
}

static int fire_cmd(hci_t hci, unsigned op, const void *params, int plen)
{
    if (!hci.ops || !hci.ops->cmd) return 0;
    return hci.ops->cmd(hci.ctx, op, params, plen);
}

static int tx_write(btlink *link, const unsigned char *pkt, int n)
{
    if (!link->hci.ops->acl_send(link->hci.ctx, pkt, n)) return 0;
    acl_pool_sent(&link->pool, now_ms());
    return 1;
}

static void tx_flush(btlink *link)
{
    long now = now_ms();
    acl_pool_fallback(&link->pool, now);
    while (link->txq_n > 0 && link->pool.outstanding < link->pool.limit) {
        txq_item *it = &link->txq[link->txq_head];
        if (it->media && it->due > now && link->txq_media <= PACE_TARGET_PKTS) break;
        if (!tx_write(link, it->d, it->len)) break;
        if (it->media) link->txq_media--;
        link->txq_head = (link->txq_head + 1) % TXQ_MAX;
        link->txq_n--;
    }
}

static chan *chan_by_scid(btlink *link, unsigned scid)
{
    chan *c = link->ch, *end = link->ch + BTLINK_CHAN_MAX;
    for (; c < end; c++)
        if (c->st != CH_CLOSED && c->scid == scid) return c;
    return NULL;
}

static chan *chan_free_slot(btlink *link)
{
    chan *c = link->ch, *end = link->ch + BTLINK_CHAN_MAX;
    for (; c < end; c++)
        if (c->st == CH_CLOSED) return c;
    return NULL;
}

static unsigned char next_sig_id(btlink *link)
{
    if (++link->sig_id == 0) link->sig_id = 1;
    return link->sig_id;
}

static void txq_remove(btlink *link, int k)
{
    int i;
    if (link->txq[(link->txq_head + k) % TXQ_MAX].media) link->txq_media--;
    for (i = k; i > 0; i--)
        link->txq[(link->txq_head + i) % TXQ_MAX] = link->txq[(link->txq_head + i - 1) % TXQ_MAX];
    link->txq_head = (link->txq_head + 1) % TXQ_MAX;
    link->txq_n--;
    link->pool.dropped++;
}

static int txq_drop_oldest_media(btlink *link)
{
    int k;
    for (k = 0; k < link->txq_n; k++)
        if (link->txq[(link->txq_head + k) % TXQ_MAX].media) {
            txq_remove(link, k);
            link->pool.media_dropped++;
            return 1;
        }
    return 0;
}

static int l2_send_frame(btlink *link, unsigned cid, const unsigned char *d, int len)
{
    unsigned char pkt[HCI_PKT_MAX];
    int frame;
    if (!link->connected || len < 0 || len > (int)sizeof pkt - 8 ||
        (len > 0 && !d)) {
        return 0;
    }
    frame = 4 + len;
    if (link->acl_mtu && frame > (int)link->acl_mtu) return 0;
    put16(pkt + 0, 0x2000u | (link->handle & 0x0FFFu));
    put16(pkt + 2, (unsigned)frame);
    put16(pkt + 4, (unsigned)len);
    put16(pkt + 6, cid);
    if (len > 0) memcpy(&pkt[8], d, (size_t)len);
    tx_flush(link);
    {
        long due = 0, now = now_ms();
        if (link->tx_is_media) {
            due = acl_pace_due(&link->media_clock, link->media_dur_ms, now, link->txq_media);
        }
        if (link->txq_n == 0 && link->pool.outstanding < link->pool.limit && due <= now)
            return tx_write(link, pkt, frame + 4);
        link->cur_due = due;
    }
    if (link->tx_is_media && link->txq_media >= (link->media_cap > 0 ? link->media_cap : MEDIA_Q_DEFAULT))
        (void)txq_drop_oldest_media(link);
    if (link->txq_n == TXQ_MAX && !txq_drop_oldest_media(link)) txq_remove(link, 0);
    {
        txq_item *it = &link->txq[(link->txq_head + link->txq_n) % TXQ_MAX];
        it->media = (unsigned char)(link->tx_is_media != 0);
        it->due = it->media ? link->cur_due : 0;
        if (it->media) link->txq_media++;
        it->len = (uint16_t)(frame + 4);
        memcpy(it->d, pkt, (size_t)(frame + 4));
        link->txq_n++;
        link->pool.queued++;
        if ((unsigned long)link->txq_n > link->pool.max_q) link->pool.max_q = (unsigned long)link->txq_n;
    }
    return 1;
}

static int sig_send(btlink *link, unsigned char code, unsigned char id,
                    const unsigned char *d, int len)
{
    unsigned char cmd[64];
    if (!link->connected) return 0;
    if (len < 0 || len + 4 > (int)sizeof cmd) return 0;
    cmd[0] = code;
    cmd[1] = id;
    cmd[2] = (unsigned char)(len & 0xFF);
    cmd[3] = (unsigned char)(len >> 8);
    if (len > 0) memcpy(&cmd[4], d, (size_t)len);
    return l2_send_frame(link, BTLINK_CID_SIGNALING, cmd, len + 4);
}

static void chan_set_state(chan *c, chan_state st)
{
    c->t_state = now_ms();
    c->st = st;
    if (st == CH_CONFIG) c->cfg_tries = 0;
    if (st != CH_OPEN) {
        c->cfg_ours_ok = 0;
        c->cfg_theirs_ok = 0;
    }
}

static int is_avdtp_media(btlink *link, chan *c)
{
    int i;
    if (!c || c->psm != BTLINK_PSM_AVDTP || c->inbound) return 0;
    for (i = 0; i < BTLINK_CHAN_MAX; i++) {
        chan *o = &link->ch[i];
        if (o == c || o->st == CH_CLOSED) continue;
        if (o->psm == BTLINK_PSM_AVDTP &&
            (o->st == CH_OPEN || o->st == CH_CONFIG || o->st == CH_CONNECTING))
            return 1;
    }
    return 0;
}

static unsigned parse_peer_mtu(const unsigned char *opt, int optlen)
{
    int i = 0;
    while (i + 1 < optlen) {
        unsigned char typ = opt[i] & 0x7f;
        unsigned char olen = opt[i + 1];
        if (i + 2 + olen > optlen) break;
        if (typ == 0x01 && olen == 2)
            return (unsigned)opt[i + 2] | ((unsigned)opt[i + 3] << 8);
        i += 2 + olen;
    }
    return 0;
}

static void chan_send_cfg_rsp(btlink *link, chan *ch, unsigned char id,
                              const unsigned char *opt, int optlen)
{
    unsigned char r[16] = { 0 };
    int n = 6;
    unsigned mtu;
    put16(r, ch->dcid);
    mtu = ch->peer_mtu;
    if (!mtu && opt && optlen > 0)
        mtu = parse_peer_mtu(opt, optlen);
    if (mtu) {
        r[6] = 0x01; r[7] = 0x02;
        put16(r + 8, mtu);
        n = 10;
        ch->peer_mtu = mtu;
    }
    sig_send(link, L2SIG_CFG_RSP, id, r, n);
}

static void chan_send_cfg(btlink *link, chan *c)
{
    unsigned char r[8];
    unsigned char id;
    unsigned mtu = c->cfg_mtu ? c->cfg_mtu : (c->peer_mtu ? c->peer_mtu : 672);
    put16(r, c->dcid);
    put16(r + 2, 0);
    id = next_sig_id(link);
    c->cfg_deferred = 0;
    c->cfg_id = id;
    c->cfg_sent_mtu = mtu;
    c->cfg_answered = 0;
    r[4] = 0x01; r[5] = 0x02;
    put16(r + 6, mtu);
    sig_send(link, L2SIG_CFG_REQ, id, r, 8);
    c->t_cfg = now_ms();
    c->cfg_tries++;
}

static void chan_resend_cfg(btlink *link, chan *c)
{
    unsigned char r[8];
    put16(r, c->dcid);
    put16(r + 2, 0);
    r[4] = 0x01; r[5] = 0x02;
    put16(r + 6, c->cfg_sent_mtu ? c->cfg_sent_mtu : 672);
    sig_send(link, L2SIG_CFG_REQ, c->cfg_id, r, 8);
    c->t_cfg = now_ms();
    c->cfg_tries++;
}

static void chan_maybe_send_deferred_cfg(btlink *link, chan *c, long now)
{
    if (!c->cfg_deferred || c->st != CH_CONFIG || c->cfg_ours_ok) return;
    if (c->cfg_theirs_ok || now - c->t_cfg >= T_CFG_DEFER_MS) {
        chan_send_cfg(link, c);
    }
}

static void chan_flush_pending_cfg(btlink *link, chan *ch)
{
    if (!ch->pending_cfg || !ch->dcid) return;
    {
        unsigned mtu = parse_peer_mtu(ch->pending_cfg_opt, ch->pending_cfg_optlen);
        if (mtu) ch->peer_mtu = mtu;
    }
    chan_send_cfg_rsp(link, ch, ch->pending_cfg_id,
                      ch->pending_cfg_opt, ch->pending_cfg_optlen);
    ch->pending_cfg = 0;
    ch->pending_cfg_optlen = 0;
    ch->cfg_theirs_ok = 1;
}

static void chan_disconnect(btlink *link, chan *c)
{
    unsigned char r[4];
    if (!c || c->st == CH_CLOSED) return;
    if (c->dcid && link->connected &&
        (c->st == CH_OPEN || c->st == CH_CONFIG || c->st == CH_CONNECTING)) {
        put16(r, c->dcid);
        put16(r + 2, c->scid);
        if (sig_send(link, L2SIG_DISC_REQ, next_sig_id(link), r, 4)) link->disc_wait++;
    }
    c->pending_cfg = 0;
    c->pending_cfg_optlen = 0;
    c->cfg_deferred = 0;
    chan_set_state(c, CH_CLOSED);
}

static void chan_try_open(btlink *link, chan *c)
{
    if (c->st == CH_CONFIG && c->cfg_ours_ok && c->cfg_theirs_ok) {
        chan_set_state(c, CH_OPEN);
        if (c->psm == BTLINK_PSM_AVCTP) {
            unsigned char r[32];
            int n;
            link->avrcp_scid = c->scid;
            n = avrcp_build_register_volume(&link->avrcp, r, (int)sizeof r);
            if (n > 0) (void)l2_send_frame(link, c->dcid, r, n);
        }
    }
}

static void handle_inbound_sdp(btlink *link, chan *c, const unsigned char *d, int len)
{
    unsigned char rsp[672];
    int max = (int)sizeof rsp, n;
    if (len < 5 || c->st != CH_OPEN) return;
    if (c->peer_mtu >= 48 && (int)c->peer_mtu < max) max = (int)c->peer_mtu;
    n = sdp_server_handle(d, len, rsp, max);
    (void)(n > 0 && l2_send_frame(link, c->dcid, rsp, n));
}

static void sig_reject(btlink *link, unsigned char ident, unsigned reason,
                       const unsigned char *data, int dlen)
{
    unsigned char r[6];
    put16(r, reason);
    if (dlen > 4) dlen = 4;
    if (dlen > 0) memcpy(r + 2, data, (size_t)dlen);
    sig_send(link, L2SIG_REJECT, ident, r, 2 + (dlen > 0 ? dlen : 0));
}

static void handle_signaling(btlink *link, const unsigned char *d, int len)
{
    const unsigned char *end = d + len;
    while (end - d >= 4) {
        const unsigned char op = d[0], ident = d[1];
        const int blen = (int)(d[2] | (d[3] << 8));
        const unsigned char *pl = &d[4];
        unsigned char out[16];
        chan *cc;
        if (blen > end - pl) break;
        switch (op) {
        case L2SIG_CONN_REQ:
            if (blen < 4) break;
            {
                unsigned psm = le16(pl);
                unsigned their_cid = le16(pl + 2);
                if (psm == BTLINK_PSM_SDP || psm == BTLINK_PSM_AVDTP ||
                    psm == BTLINK_PSM_AVCTP || psm == BTLINK_PSM_AVCTP_BR ||
                    psm == BTLINK_PSM_RFCOMM) {
                    chan *inc = chan_free_slot(link);
                    if (!inc) {
                        put16(out, 0);
                        put16(out + 2, their_cid);
                        put16(out + 4, 0x0004);
                        put16(out + 6, 0);
                        sig_send(link, L2SIG_CONN_RSP, ident, out, 8);
                        break;
                    }
                    memset(inc, 0, sizeof *inc);
                    inc->psm = psm;
                    inc->inbound = 1;
                    inc->scid = link->next_scid++;
                    if (link->next_scid < 0x0040) link->next_scid = 0x0040;
                    inc->dcid = their_cid;
                    chan_set_state(inc, CH_CONFIG);
                    put16(out, inc->scid);
                    put16(out + 2, their_cid);
                    put16(out + 4, 0);
                    put16(out + 6, 0);
                    sig_send(link, L2SIG_CONN_RSP, ident, out, 8);
                    chan_send_cfg(link, inc);
                } else {
                    put16(out, 0);
                    put16(out + 2, their_cid);
                    put16(out + 4, 0x0002);
                    put16(out + 6, 0);
                    sig_send(link, L2SIG_CONN_RSP, ident, out, 8);
                }
            }
            break;

        case L2SIG_CONN_RSP:
            if (blen < 8) break;
            cc = chan_by_scid(link, le16(pl + 2));
            if (!cc || cc->st != CH_CONNECTING) break;
            {
                unsigned result = le16(pl + 4);
                unsigned dcid = le16(pl);
                if (result == 1) {
                    if (dcid) cc->dcid = dcid;
                    if (!cc->conn_pending) {
                        cc->conn_pending = 1;
                        cc->t_state = now_ms();
                    }
                    if (cc->pending_cfg && cc->dcid)
                        chan_flush_pending_cfg(link, cc);
                    break;
                }
                if (result != 0) {
                    cc->pending_cfg = 0;
                    chan_set_state(cc, CH_CLOSED);
                    break;
                }
                cc->dcid = dcid;
                {
                    int theirs_ok = cc->cfg_theirs_ok;
                    chan_set_state(cc, CH_CONFIG);
                    cc->cfg_theirs_ok = theirs_ok;
                }
                chan_flush_pending_cfg(link, cc);
                if (is_avdtp_media(link, cc) && !cc->cfg_theirs_ok) {
                    cc->cfg_deferred = 1;
                    cc->t_cfg = now_ms();
                } else {
                    chan_send_cfg(link, cc);
                }
                chan_try_open(link, cc);
            }
            break;

        case L2SIG_CFG_REQ:
            if (blen < 4) break;
            cc = chan_by_scid(link, le16(pl));
            if (!cc) {
                {
                    unsigned char cid2[4];
                    put16(cid2, le16(pl));
                    put16(cid2 + 2, 0);
                    sig_reject(link, ident, 0x0002, cid2, 4);
                }
                break;
            }
            {
                int optlen = blen > 4 ? blen - 4 : 0;
                const unsigned char *opt = pl + 4;
                unsigned flags = le16(pl + 2);
                unsigned mtu = parse_peer_mtu(opt, optlen);
                if (mtu) {
                    cc->peer_mtu = mtu;
                }
                if (cc->st == CH_CONNECTING && !cc->dcid) {
                    cc->pending_cfg = 1;
                    cc->pending_cfg_id = ident;
                    cc->pending_cfg_optlen = optlen > CFG_OPT_MAX ? CFG_OPT_MAX : optlen;
                    if (cc->pending_cfg_optlen > 0)
                        memcpy(cc->pending_cfg_opt, opt, (size_t)cc->pending_cfg_optlen);
                    break;
                }
                if (cc->st == CH_CONNECTING) {
                    int ours_was = cc->cfg_ours_ok;
                    chan_set_state(cc, CH_CONFIG);
                    cc->cfg_ours_ok = ours_was;
                }
                if (flags & 0x0001) {
                    unsigned char r[6];
                    put16(r, cc->dcid);
                    put16(r + 2, 0x0001);
                    put16(r + 4, 0);
                    sig_send(link, L2SIG_CFG_RSP, ident, r, 6);
                    break;
                }
                chan_send_cfg_rsp(link, cc, ident, opt, optlen);
                if (cc->st == CH_OPEN) {
                    long now = now_ms();
                    int media = is_avdtp_media(link, cc);
                    if (media && hci_is_mediatek()) {
                        if (!cc->reconf_wait && cc->reconf_n < REBIND_MAX &&
                            cc->cfg_answered) {
                            cc->reconf_n++;
                            cc->reconf_wait = 1;
                            chan_send_cfg(link, cc);
                        } else if (!cc->reconf_wait) {
                            cc->rebind_at = now + T_REBIND_SETTLE;
                        }
                    }
                }
                if (!cc->cfg_ours_ok && cc->cfg_tries == 0) {
                    chan_send_cfg(link, cc);
                } else if (cc->cfg_deferred && !cc->cfg_ours_ok) {
                    chan_send_cfg(link, cc);
                }
                cc->cfg_theirs_ok = 1;
                chan_try_open(link, cc);
            }
            break;

        case L2SIG_CFG_RSP:
            if (blen < 6) break;
            cc = chan_by_scid(link, le16(pl));
            if (!cc) {
                break;
            }
            {
                unsigned result = le16(pl + 4);
                if (result == 0) {
                    cc->cfg_ours_ok = 1;
                    if (ident == cc->cfg_id) cc->cfg_answered = 1;
                    if (cc->st == CH_OPEN && cc->reconf_wait) {
                        cc->reconf_wait = 0;
                        cc->rebind_at = now_ms() + T_REBIND_SETTLE;
                    }
                    chan_try_open(link, cc);
                } else {
                    cc->cfg_want_mtu = 1;
                    if (cc->peer_mtu) cc->cfg_mtu = cc->peer_mtu;
                    cc->cfg_ours_ok = 0;
                    if (cc->st == CH_CONFIG && cc->cfg_tries < CFG_TRIES)
                        chan_send_cfg(link, cc);
                }
            }
            break;

        case L2SIG_DISC_REQ:
            if (blen < 4) break;
            sig_send(link, L2SIG_DISC_RSP, ident, pl, 4);
            cc = chan_by_scid(link, le16(pl));
            if (cc) chan_set_state(cc, CH_CLOSED);
            break;

        case L2SIG_INFO_RSP:
            if (ident == link->info_wait_id) link->info_got = 1;
            break;

        case L2SIG_DISC_RSP:
            if (link->disc_wait > 0) link->disc_wait--;
            break;
        case L2SIG_ECHO_RSP:
            break;

        case L2SIG_ECHO_REQ:
            sig_send(link, L2SIG_ECHO_RSP, ident, pl, blen < 32 ? blen : 32);
            break;

        case L2SIG_INFO_REQ:
            if (blen < 2) break;
            memset(out, 0, sizeof out);
            put16(out, le16(pl));
            if (le16(pl) == 2) {
                sig_send(link, L2SIG_INFO_RSP, ident, out, 8);
            } else if (le16(pl) == 3) {
                out[4] = 0x02;
                sig_send(link, L2SIG_INFO_RSP, ident, out, 12);
            } else {
                put16(out + 2, 1);
                sig_send(link, L2SIG_INFO_RSP, ident, out, 4);
            }
            break;

        case L2SIG_REJECT:
            break;

        default:
            sig_reject(link, ident, 0x0000, NULL, 0);
            break;
        }
        d = pl + blen;
    }
}

static void avrcp_send(btlink *link, const unsigned char *p, int n)
{
    chan *c = link->avrcp_scid ? chan_by_scid(link, link->avrcp_scid) : NULL;
    if (c && c->st == CH_OPEN && n > 0) (void)l2_send_frame(link, c->dcid, p, n);
}

static void handle_avctp(btlink *link, chan *c, const unsigned char *d, int len)
{
    unsigned char r[128];
    int n;
    if (c->psm == BTLINK_PSM_AVCTP_BR) {
        if (len < 4 || (d[0] & 0x02)) return;
        r[0] = (unsigned char)((d[0] & 0xF0) | 0x02);
        r[1] = d[1]; r[2] = d[2];
        r[3] = 0xA0; r[4] = 0x00; r[5] = 0x01; r[6] = 0x00;
        (void)l2_send_frame(link, c->dcid, r, 7);
        return;
    }
    link->avrcp_scid = c->scid;
    link->avrcp.now_ms = now_ms();
    n = avrcp_input(&link->avrcp, d, len, r, (int)sizeof r);
    if (n > 0) (void)l2_send_frame(link, c->dcid, r, n);
    if (link->avrcp.need_register) {
        link->avrcp.need_register = 0;
        n = avrcp_build_register_volume(&link->avrcp, r, (int)sizeof r);
        avrcp_send(link, r, n);
    }
    if (link->avrcp.need_batt) {
        n = avrcp_build_register_battery(&link->avrcp, r, (int)sizeof r);
        avrcp_send(link, r, n);
    }
}

static void hfp_send(void *ud, const unsigned char *p, int n)
{
    btlink *link = ud;
    chan *c = link->hfp_scid ? chan_by_scid(link, link->hfp_scid) : NULL;
    if (c && c->st == CH_OPEN) (void)l2_send_frame(link, c->dcid, p, n);
}

static void handle_frame(btlink *link, unsigned cid, const unsigned char *d, int len)
{
    chan *c;
    if (cid == BTLINK_CID_SIGNALING) {
        handle_signaling(link, d, len);
        return;
    }
    c = chan_by_scid(link, cid);
    if (!c || c->st != CH_OPEN) return;
    if (c->inbound && c->psm == BTLINK_PSM_SDP) {
        handle_inbound_sdp(link, c, d, len);
        return;
    }
    if (c->psm == BTLINK_PSM_AVCTP || c->psm == BTLINK_PSM_AVCTP_BR) {
        handle_avctp(link, c, d, len);
        return;
    }
    if (c->inbound && c->psm == BTLINK_PSM_RFCOMM) {
        if (link->hfp_scid != c->scid) {
            int b = link->hfp.battery, bs = link->hfp.battery_seq, src = link->hfp.battery_src;
            hfp_init(&link->hfp, hfp_send, link, NULL);
            link->hfp.battery = b; link->hfp.battery_seq = bs; link->hfp.battery_src = src;
            link->hfp_scid = c->scid;
        }
        hfp_input(&link->hfp, d, len);
        return;
    }
    if (c->inbound && !c->rx && link->in_rx && c->psm == link->in_rx_psm) {
        link->in_rx(link->in_rx_ud, c->scid, d, len);
        return;
    }
    if (c->inbound && c->psm == BTLINK_PSM_AVDTP && !c->rx && !c->wait_armed) {
        if (link->n_early < 6 && len <= 160) {
            link->early[link->n_early].scid = c->scid;
            link->early[link->n_early].len = len;
            memcpy(link->early[link->n_early].d, d, (size_t)len);
            link->n_early++;
        }
        return;
    }
    if (c->wait_armed && c->wait_buf && len <= c->wait_max) {
        memcpy(c->wait_buf, d, (size_t)len);
        c->wait_len = len;
        c->wait_armed = 0;
    }
    if (c->rx) c->rx(c->rx_ud, c->scid, d, len);
}

#define ACL_PB_CONTINUE 0x1
#define ACL_PB_START    0x2

static void acl_reset(btlink *link)
{
    link->rx_len = 0;
    link->rx_need = 0;
}

static void acl_try_deliver(btlink *link)
{
    int pdu;
    if (link->rx_len < 4) return;
    if (link->rx_need == 0) {
        link->rx_need = (int)le16(link->rx) + 4;
        if (link->rx_need > (int)sizeof link->rx) {
            acl_reset(link);
            return;
        }
    }
    if (link->rx_len < link->rx_need) return;
    pdu = link->rx_need;
    acl_reset(link);
    handle_frame(link, le16(link->rx + 2), link->rx + 4, pdu - 4);
}

static void handle_acl(btlink *link, const unsigned char *pkt, int len)
{
    unsigned word, handle, flags;
    int frag;
    const unsigned char *body = pkt + 4;
    if (!link || len < 4) return;
    word   = le16(pkt);
    handle = word & 0x0FFF;
    flags  = (word >> 12) & 0x3;
    frag   = (int)le16(pkt + 2);
    if (handle != (link->handle & 0x0FFF)) return;
    if (frag > len - 4) {
        frag = len - 4;
    }
    if (flags == ACL_PB_CONTINUE) {
        if (link->rx_len == 0) {
            return;
        }
    } else {
        acl_reset(link);
    }
    if (frag > (int)sizeof link->rx - link->rx_len) {
        acl_reset(link);
        return;
    }
    memcpy(&link->rx[link->rx_len], body, (size_t)frag);
    link->rx_len += frag;
    acl_try_deliver(link);
}

static int disconnect_handle(btlink *link, unsigned h, int wait_ms)
{
    unsigned char p[3];
    long deadline;
    if (!link || !h || h > 0x0EFF) return 0;
    put16(p, h);
    p[2] = 0x13;
    link->pending_disc = h;
    link->pending_disc_done = 0;
    if (!fire_cmd(link->hci, BTA_OP_DISCONNECT, p, 3)) {
        link->pending_disc = 0;
        link->purge_fail = 1;
        return -1;
    }
    deadline = now_ms() + (wait_ms > 0 ? wait_ms : 1500);
    while (now_ms() < deadline) {
        if (btlink_pump(link, 40) < 0) {
            link->pending_disc = 0;
            link->purge_fail = 1;
            return -1;
        }
        if (link->pending_disc_done) {
            link->pending_disc = 0;
            return 1;
        }
    }
    link->pending_disc = 0;
    return 0;
}

static void cand_add(unsigned *cands, int *n, int max, unsigned h)
{
    int j;
    if (!h || h > 0x0EFF) return;
    for (j = 0; j < *n; j++) if (cands[j] == h) return;
    if (*n < max) cands[(*n)++] = h;
}

static int drop_known_handles(btlink *link)
{
    unsigned cands[2];
    int n = 0, i, rc;
    last_handle_check();
    if (link->connected) cand_add(cands, &n, 2, link->handle);
    if (s_last_acl_handle && s_last_acl_handle != link->handle)
        cand_add(cands, &n, 2, s_last_acl_handle);
    if (n == 0) {
        return 1;
    }
    for (i = 0; i < n; i++) {
        rc = disconnect_handle(link, cands[i], 1500);
        if (rc < 0) return -1;
        if (cands[i] == s_last_acl_handle) s_last_acl_handle = 0;
    }
    return 0;
}

static int s_ps_held, s_ps_old = -1;
void btlink_page_scan_hold(hci_t hci, int on)
{
    unsigned char cc[16], se;
    int cc_len = 0;
    if (on && !s_ps_held) {
        s_ps_old = -1;
        if (hci_cmd_sync(hci, BTA_OP_READ_SCAN_ENABLE, NULL, 0, cc, &cc_len, (int)sizeof cc) &&
            cc_len >= 7)
            s_ps_old = cc[6];
        if (s_ps_old < 0) return;
        if (!(s_ps_old & 0x02)) {
            se = (unsigned char)(s_ps_old | 0x02);
            if (!hci_cmd_sync(hci, BTA_OP_WRITE_SCAN_ENABLE, &se, 1, NULL, NULL, 0)) return;
        }
        s_ps_held = 1;
    } else if (!on && s_ps_held) {
        s_ps_held = 0;
        if (s_ps_old >= 0 && !(s_ps_old & 0x02)) {
            se = (unsigned char)s_ps_old;
            (void)hci_cmd_sync(hci, BTA_OP_WRITE_SCAN_ENABLE, &se, 1, NULL, NULL, 0);
        }
    }
}

int btlink_drop_stale(btlink *link, const unsigned char addr[6])
{
    long w;
    if (!link) return 0;
    if (addr) memcpy(link->addr, addr, 6);
    link->purge_fail = 0;
    {
        int dr = drop_known_handles(link);
        if (dr < 0) {
            return 0;
        }
        if (dr == 1) return 1;
    }
    w = now_ms() + 400;
    while (now_ms() < w) {
        if (btlink_pump(link, 40) < 0) break;
    }
    return 1;
}

static void handle_event(btlink *link, const unsigned char *ev, int ev_len)
{
    if (ev_len < 1) return;
    if (ev[0] == 0x0E && ev_len >= 9 && link->connected) {
        unsigned cop = (unsigned)ev[3] | ((unsigned)ev[4] << 8);
        unsigned h = ((unsigned)ev[6] | ((unsigned)ev[7] << 8)) & 0x0FFF;
        if ((cop == 0x1403 || cop == 0x1405) && h == link->handle) {
            if (ev[5] == 0) {
                if (cop == 0x1405) link->rssi = (signed char)ev[8];
                else link->lq = ev[8];
            }
            return;
        }
    }

    if (ev[0] == 0x0F && ev_len >= 6) {
        unsigned rop = (unsigned)ev[4] | ((unsigned)ev[5] << 8);
        if (rop == BTA_OP_CREATE_CONNECTION) {
            if (ev[2] == 0x0B) {
                link->need_drop = 1;
                link->retry_create = 1;
            }
        } else if ((rop == 0x0409 || rop == 0x040A) && ev[2] != 0) {
            if (rop == 0x0409 && link->acc_got && !link->connected) {
                link->cc_fail = ev[2];
                acl_track_request_clear(link->addr);
            }
        } else if (rop == BTA_OP_AUTH_REQUESTED && ev[2] != 0) {
            link->auth_sent = 0;
            link->t_conn = now_ms();
        }
        return;
    }

    if (ev[0] == 0x04 && ev_len >= 12 && ev[11] != 0x01 && link->connected &&
        same_addr(ev + 2, link->addr)) {
        unsigned char rp[7];
        memcpy(rp, ev + 2, 6);
        rp[6] = 0x0D;
        (void)fire_cmd(link->hci, 0x042A, rp, 7);
        return;
    }

    if (ev[0] == 0x04 && ev_len >= 12 && ev[11] == 0x01) {
        int k;
        if (!link->acc_n || link->connected || link->acc_got) return;
        if (bta_block_has(ev + 2)) return;
        for (k = 0; k < link->acc_n; k++) {
            if (!same_addr(ev + 2, link->acc_addr[k])) continue;
            {
                unsigned char ap[7];
                memcpy(link->addr, ev + 2, 6);
                memcpy(link->link_key, link->acc_key[k], 16);
                link->key_type = link->acc_kt[k];
                link->have_key = 1;
                link->fresh_pair = 0;
                link->acc_got = k + 1;
                memcpy(ap, ev + 2, 6);
                ap[6] = (s_acc_peri && same_addr(ev + 2, s_acc_peri_addr)) ? 0x01 : 0x00;
                fire_cmd(link->hci, 0x0409, ap, 7);
                acl_track_request_clear(ev + 2);
            }
            break;
        }
        return;
    }

    if (ev[0] == 0x03 && ev_len >= 13 && same_addr(ev + 5, link->addr)) {
        if (ev[2] != 0) {
            link->connected = 0;
            if (ev[2] == 0x0B) {
                link->need_drop = 1;
                link->retry_create = 1;
            } else {
                link->cc_fail = ev[2];
                if (link->acc_got && ev[2] != 0x10) {
                    memcpy(s_acc_peri_addr, ev + 5, 6);
                    s_acc_peri = 1;
                }
            }
            return;
        }
        link->handle = le16(ev + 3) & 0x0FFF;
        link->connected = 1;
        if (same_addr(ev + 5, s_page_addr)) s_paging = 0;
        s_disc_reason = 0;
        link->t_conn = now_ms();
        s_last_acl_handle = link->handle;
        s_last_acl_epoch = acl_track_handle_epoch(link->handle);
        if (btlink_on_acl_up) btlink_on_acl_up(link->addr);
        {
            unsigned char co[2];
            put16(co, link->handle);
            (void)fire_cmd(link->hci, 0x041F, co, 2);
        }
        if (!link->name[0] || !strcmp(link->name, "-")) {
            unsigned char rn[10];
            memcpy(rn, link->addr, 6);
            rn[6] = 0x01; rn[7] = 0; rn[8] = 0; rn[9] = 0;
            (void)fire_cmd(link->hci, 0x0419, rn, 10);
        }
        {
            unsigned char lp[4];
            put16(lp, link->handle);
            put16(lp + 2, 0x0001);
            fire_cmd(link->hci, 0x080D, lp, 4);
            put16(lp + 2, 3200);
            fire_cmd(link->hci, 0x0C37, lp, 4);
        }
        return;
    }

    if (ev[0] == 0x05 && ev_len >= 6) {
        unsigned dh = le16(ev + 3) & 0x0FFF;
        if (link->pending_disc && dh == (link->pending_disc & 0x0FFF)) {
            link->pending_disc_done = 1;
        }
        if (link->connected && dh == (link->handle & 0x0FFF)) {
            (void)acl_pool_disconnected(&link->pool, now_ms());
            link->txq_n = link->txq_media = 0;
            link->txq_head = 0;
            s_disc_reason = ev[5];
            if (link->acc_n && link->acc_got && !link->enc_on) link->acc_dropped = 1;
            link->connected = 0;
        }
        if (s_last_acl_handle == dh) s_last_acl_handle = 0;
        return;
    }

    if (ev[0] == 0x06 && ev_len >= 5 && link->connected &&
        (le16(ev + 3) & 0x0FFF) == (link->handle & 0x0FFF)) {
        if (ev[2] == 0) {
            link->auth_ok = 1;
        }
        return;
    }

    if (ev[0] == 0x08 && ev_len >= 6 && link->connected &&
        (le16(ev + 3) & 0x0FFF) == (link->handle & 0x0FFF)) {
        if (!ev[2] && ev[5] != 0) {
            link->auth_ok = link->enc_on = 1;
        }
        return;
    }

    if (ev[0] == 0x14 && ev_len >= 8 &&
        (le16(ev + 3) & 0x0FFF) == (link->handle & 0x0FFF)) {
        unsigned mode = ev[5];
        if (!ev[2] && mode == 2) {
            unsigned char h[2];
            put16(h, link->handle);
            fire_cmd(link->hci, 0x0804, h, 2);
        }
        return;
    }

    if (ev[0] == 0x13 && ev_len >= 3) {
        const unsigned char *e = ev + 3, *stop = ev + ev_len;
        int left = ev[2];
        for (; left > 0 && e + 4 <= stop; left--, e += 4) {
            if ((le16(e) & 0x0FFF) != (link->handle & 0x0FFF)) continue;
            acl_pool_credit(&link->pool, (int)le16(e + 2), 1, now_ms());
        }
        return;
    }

    if (ev[0] == 0x16 && ev_len >= 8 && same_addr(ev + 2, link->addr)) {
        unsigned char pin[23] = { 0 };
        int q;
        for (q = 0; q < 6; q++) pin[q] = ev[2 + q];
        pin[6] = 4;
        pin[7] = pin[8] = pin[9] = pin[10] = '0';
        fire_cmd(link->hci, BTA_OP_PIN_CODE_REPLY, pin, (int)sizeof pin);
        return;
    }

    if (ev[0] == 0x17 && ev_len >= 8 && same_addr(ev + 2, link->addr)) {
        unsigned char kr[22];
        int q;
        if (!link->have_key) {
            fire_cmd(link->hci, BTA_OP_LINK_KEY_NEG_REPLY, ev + 2, 6);
            return;
        }
        for (q = 0; q < 6; q++) kr[q] = ev[2 + q];
        for (q = 0; q < 16; q++) kr[6 + q] = link->link_key[q];
        fire_cmd(link->hci, BTA_OP_LINK_KEY_REPLY, kr, (int)sizeof kr);
        return;
    }

    if (ev[0] == 0x18 && ev_len >= 25 && same_addr(ev + 2, link->addr)) {
        link->have_key = 1;
        link->key_type = ev[24];
        memcpy(link->link_key, &ev[8], sizeof link->link_key);
        return;
    }

    if (ev[0] == 0x31 && ev_len >= 8 && same_addr(ev + 2, link->addr)) {
        unsigned char io[9] = { 0, 0, 0, 0, 0, 0, 0x03, 0x00, 0x04 };
        int q;
        for (q = 0; q < 6; q++) io[q] = ev[2 + q];
        fire_cmd(link->hci, BTA_OP_IO_CAP_REPLY, io, (int)sizeof io);
        return;
    }

    if (ev[0] == 0x07 && ev_len >= 9 && ev[2] == 0 && same_addr(ev + 3, link->addr)) {
        int k, m = ev_len - 9;
        if (m > (int)sizeof link->name - 1) m = (int)sizeof link->name - 1;
        for (k = 0; k < m && ev[9 + k]; k++) link->name[k] = (char)ev[9 + k];
        link->name[k] = 0;
        return;
    }

    if (ev[0] == 0x33 && ev_len >= 8 && same_addr(ev + 2, link->addr)) {
        fire_cmd(link->hci, BTA_OP_USER_CONFIRM_REPLY, ev + 2, 6);
        return;
    }
}

static void advance_auth(btlink *link)
{
    unsigned char p[4];
    long now = now_ms();
    if (!link->connected) return;
    if (!link->auth_ok && !link->auth_sent &&
        now - link->t_conn >= (link->fresh_pair ? 0 : 800)) {
        put16(p, link->handle);
        fire_cmd(link->hci, BTA_OP_AUTH_REQUESTED, p, 2);
        link->auth_sent = 1;
    }
    if (link->auth_ok && !link->enc_on && !link->enc_sent) {
        put16(p, link->handle);
        p[2] = 1;
        fire_cmd(link->hci, BTA_OP_SET_ENCRYPTION, p, 3);
        link->enc_sent = 1;
    }
}

static void chan_tick(btlink *link, chan *c, long now)
{
    int mtk = hci_is_mediatek();
    long cfg_lim = is_avdtp_media(link, c) ? T_CFG_TIMEOUT_MEDIA :
                   (link->cfg_timeout_ms > 0 ? link->cfg_timeout_ms : T_CFG_TIMEOUT);
    if (c->st == CH_CONNECTING &&
        now - c->t_state > (c->conn_pending ? T_CHAN_PENDING :
                            c->psm == BTLINK_PSM_AVDTP ? T_CHAN_CONNECT_AV : T_CHAN_CONNECT)) {
        chan_disconnect(link, c);
    } else if (c->st == CH_CONFIG && c->cfg_deferred) {
        chan_maybe_send_deferred_cfg(link, c, now);
    } else if (c->st == CH_CONFIG && now - c->t_state > cfg_lim) {
        chan_disconnect(link, c);
    } else if (c->st == CH_OPEN && c->reconf_wait &&
               now - c->t_cfg >= T_CFG_ASSUME_MTK) {
        c->reconf_wait = 0;
        c->cfg_answered = 1;
        c->rebind_at = now + T_REBIND_SETTLE;
    } else if (c->st == CH_CONFIG && mtk && !c->cfg_ours_ok && c->cfg_theirs_ok &&
               !c->cfg_deferred && c->cfg_tries > 0) {
        if (now - c->t_cfg >= T_CFG_ASSUME_MTK) {
            c->cfg_ours_ok = 1;
            c->cfg_answered = 1;
            chan_try_open(link, c);
        }
    } else if (c->st == CH_CONFIG && c->cfg_ours_ok && !c->cfg_theirs_ok &&
               !c->cfg_nudged && now - c->t_cfg >= (mtk ? T_CFG_NUDGE_MTK : T_CFG_NUDGE)) {
        c->cfg_nudged = 1;
        c->cfg_ours_ok = 0;
        chan_send_cfg(link, c);
    } else if (c->st == CH_CONFIG && !c->cfg_ours_ok && !c->cfg_deferred &&
               now - c->t_cfg >= (mtk ? T_CFG_RESEND_MTK : T_CFG_RESEND)) {
        if (c->cfg_tries >= CFG_TRIES) {
            chan_disconnect(link, c);
        } else if (mtk && c->cfg_tries > 0) {
            chan_resend_cfg(link, c);
        } else {
            if (c->cfg_tries >= 2 && !c->cfg_want_mtu) {
                c->cfg_want_mtu = 1;
                if (c->peer_mtu) c->cfg_mtu = c->peer_mtu;
            }
            chan_send_cfg(link, c);
        }
    }
}

btlink *btlink_create(hci_t hci, int acl_mtu, int acl_buffers)
{
    btlink *link = calloc(1, sizeof *link);
    if (!link) return NULL;
    link->hci = hci;
    link->acl_mtu = acl_mtu > 0 ? (unsigned)acl_mtu : 1021;
    link->pool.limit = (acl_buffers > 0 ? acl_buffers : 7) - ACL_RESERVE;
    if (link->pool.limit < 1) link->pool.limit = 1;
    link->next_scid = 0x0040;
    avrcp_init(&link->avrcp, 64);
    hfp_init(&link->hfp, hfp_send, link, NULL);
    link->rssi = 127;
    link->lq = -1;
    return link;
}

void btlink_destroy(btlink *link)
{
    if (!link) return;
    btlink_disconnect(link);
    free(link);
}

int btlink_is_up(const btlink *link)
{
    return link && link->connected && link->enc_on;
}

unsigned btlink_handle(const btlink *link)
{
    return link ? link->handle : 0;
}

const unsigned char *btlink_addr(const btlink *link)
{
    return link ? link->addr : NULL;
}

int btlink_pump(btlink *link, int timeout_ms)
{
    unsigned char buf[HCI_PKT_MAX];
    int n, i;
    long now;
    if (!link || !link->hci.ops) return -1;
    if (link->hci.ops->pump(link->hci.ctx, timeout_ms) < 0) {
        link->dead = 1;
        return -1;
    }
    while ((n = link->hci.ops->next_event(link->hci.ctx, buf, (int)sizeof buf)) > 0)
        handle_event(link, buf, n);
    while ((n = link->hci.ops->next_acl(link->hci.ctx, buf, (int)sizeof buf)) > 0)
        handle_acl(link, buf, n);
    tx_flush(link);
    advance_auth(link);
    now = now_ms();
    if (link->connected && link->enc_on && now >= link->lq_next) {
        unsigned char hp[2];
        put16(hp, link->handle);
        (void)fire_cmd(link->hci, link->lq_turn ? 0x1403 : 0x1405, hp, 2);
        link->lq_turn = !link->lq_turn;
        link->lq_next = now + BTLINK_LQ_POLL_MS;
    }
    for (i = 0; i < BTLINK_CHAN_MAX; i++) {
        if (link->ch[i].st != CH_CLOSED)
            chan_tick(link, &link->ch[i], now);
    }
    return link->dead ? -1 : 0;
}

int (*btlink_abort_connect)(const unsigned char addr[6]);
int (*btlink_saved_peer)(const unsigned char addr[6]);

void btlink_reject_request(hci_t hci, const unsigned char addr[6], unsigned char reason)
{
    unsigned char rp[7];
    memcpy(rp, addr, 6);
    rp[6] = reason;
    (void)fire_cmd(hci, 0x040A, rp, 7);
    acl_track_request_clear(addr);
}

void btlink_accept_request(hci_t hci, const unsigned char addr[6], int stay_peripheral)
{
    unsigned char ap[7];
    memcpy(ap, addr, 6);
    ap[6] = stay_peripheral ? 0x01 : 0x00;
    (void)fire_cmd(hci, 0x0409, ap, 7);
    acl_track_request_clear(addr);
}

void btlink_hci_disconnect(hci_t hci, unsigned handle, unsigned char reason)
{
    unsigned char dp[3];
    put16(dp, handle & 0x0FFF);
    dp[2] = reason;
    (void)fire_cmd(hci, 0x0406, dp, 3);
}

int btlink_is_incoming(const btlink *link)
{
    return link && link->acc_got != 0;
}
int (*btlink_press_is_for)(const unsigned char addr[6]);
void (*btlink_on_acl_up)(const unsigned char addr[6]);

static void reset_link_state(btlink *link)
{
    int i;
    int volume = link->avrcp.volume;
    link->connected = link->auth_sent = link->auth_ok = link->enc_sent = link->enc_on = 0;
    link->handle = 0;
    link->retry_create = link->create_retries = link->purge_fail = 0;
    link->need_drop = 0;
    link->cc_fail = 0;
    link->acc_dropped = 0;
    link->pending_disc = 0;
    link->pending_disc_done = 0;
    link->info_done = 0;
    link->info_wait_id = 0;
    link->info_got = 0;
    link->txq_n = link->txq_head = link->txq_media = 0;
    link->tx_is_media = 0;
    link->cur_due = 0;
    link->media_clock = 0;
    link->sig_id = 0;
    link->pool.outstanding = 0;
    link->acc_n = link->acc_got = 0;
    link->disc_wait = 0;
    link->rx_len = 0;
    link->rx_need = 0;
    link->n_early = 0;
    link->fresh_pair = 0;
    link->have_key = 0;
    link->rssi = 127;
    link->lq = -1;
    link->lq_next = 0;
    link->lq_turn = 0;
    link->avrcp_scid = 0;
    link->hfp_scid = 0;
    link->next_scid = 0x0040;
    link->name[0] = 0;
    avrcp_init(&link->avrcp, volume);
    hfp_init(&link->hfp, hfp_send, link, NULL);
    for (i = 0; i < BTLINK_CHAN_MAX; i++) memset(&link->ch[i], 0, sizeof link->ch[i]);
}

int btlink_adopt(btlink *link, unsigned handle, const unsigned char addr[6],
                 const unsigned char link_key[16], unsigned char key_type,
                 const char *name)
{
    unsigned char lp[4];
    if (!link || !addr || !handle) return 0;
    reset_link_state(link);
    memcpy(link->addr, addr, 6);
    if (link_key) {
        memcpy(link->link_key, link_key, 16);
        link->key_type = key_type;
        link->have_key = 1;
    } else {
        link->have_key = 0;
    }
    link->fresh_pair = 0;
    snprintf(link->name, sizeof link->name, "%s", name ? name : "");
    link->handle = handle & 0x0FFF;
    link->connected = link->auth_ok = link->enc_on = 1;
    link->auth_sent = link->enc_sent = 1;
    link->t_conn = now_ms();
    s_last_acl_handle = link->handle;
    s_last_acl_epoch = acl_track_handle_epoch(link->handle);
    put16(lp, link->handle);
    put16(lp + 2, 0x0001);
    fire_cmd(link->hci, 0x080D, lp, 4);
    return 1;
}

int btlink_accept(btlink *link, const unsigned char (*addrs)[6],
                  const unsigned char (*keys)[16], const unsigned char *key_types,
                  int n, int timeout_ms, int *which)
{
    unsigned char se = 0, cc[8];
    int cc_len = 0, old = -1, ok = 0, k, dropped = 0;
    long deadline, accept_deadline = 0;
    if (!link || n <= 0) return 0;
    if (n > 8) n = 8;
    reset_link_state(link);
    memset(link->addr, 0, 6);
    link->acc_n = n;
    for (k = 0; k < n; k++) {
        memcpy(link->acc_addr[k], addrs[k], 6);
        memcpy(link->acc_key[k], keys[k], 16);
        link->acc_kt[k] = key_types[k];
    }

    for (k = 0; k < n; k++) {
        long age = acl_track_request_age(link->acc_addr[k], now_ms());
        if (age >= 0 && age < ACL_REQ_PENDING_MS && !acl_track_handle(link->acc_addr[k])) {
            unsigned char fake[12];
            fake[0] = 0x04; fake[1] = 10;
            memcpy(fake + 2, link->acc_addr[k], 6);
            fake[8] = fake[9] = fake[10] = 0; fake[11] = 0x01;
            handle_event(link, fake, 12);
            break;
        }
    }
    if (s_ps_held) {
        old = 0x02;
    } else if (hci_cmd_sync(link->hci, BTA_OP_READ_SCAN_ENABLE, NULL, 0, cc, &cc_len, (int)sizeof cc) &&
        cc_len >= 7)
        old = cc[6];
    if (old < 0 || !(old & 0x02)) {
        se = (unsigned char)((old < 0 ? 0 : old) | 0x02);
        (void)hci_cmd_sync(link->hci, BTA_OP_WRITE_SCAN_ENABLE, &se, 1, NULL, NULL, 0);
    }
    deadline = now_ms() + timeout_ms;
    while (now_ms() < deadline) {
        if (btlink_pump(link, 40) < 0) break;
        if (link->acc_got && link->acc_dropped && !link->connected) {
            dropped = 1;
            memcpy(s_acc_peri_addr, link->acc_addr[link->acc_got - 1], 6);
            s_acc_peri = 1;
            break;
        }
        if (btlink_abort_connect) {
            int stop = 0;
            for (k = 0; k < link->acc_n && !stop; k++) stop = btlink_abort_connect(link->acc_addr[k]);
            if (stop && link->acc_got && btlink_press_is_for &&
                btlink_press_is_for(link->acc_addr[link->acc_got - 1]))
                stop = 0;
            if (stop) {
                if (link->connected) {
                    unsigned char dp[3];
                    put16(dp, link->handle);
                    dp[2] = 0x13;
                    fire_cmd(link->hci, BTA_OP_DISCONNECT, dp, 3);
                }
                break;
            }
        }
        if (link->connected && link->enc_on) { ok = 1; break; }
        if (link->acc_got && !link->connected && link->cc_fail) break;
        if (link->acc_got && link->connected && now_ms() - link->t_conn > 25000) {
            break;
        }
        if (link->acc_got && !link->connected && !link->cc_fail && !accept_deadline) {
            accept_deadline = now_ms() + 8000;
            if (deadline < accept_deadline) deadline = accept_deadline;
        }
    }
    if (old >= 0 && !(old & 0x02)) {
        se = (unsigned char)old;
        (void)hci_cmd_sync(link->hci, BTA_OP_WRITE_SCAN_ENABLE, &se, 1, NULL, NULL, 0);
    }
    if (ok) {
        if (which) *which = link->acc_got - 1;
        acl_track_request_clear(link->acc_addr[link->acc_got - 1]);
    } else if (link->acc_got && !dropped) {
        acl_track_request_clear(link->acc_addr[link->acc_got - 1]);
    }
    if (!ok) {
        link->acc_got = 0;
        link->acc_dropped = 0;
    }
    link->acc_n = 0;
    return ok;
}

int btlink_last_connect_fail(void)
{
    return s_connect_fail;
}

int btlink_last_disc_reason(void)
{
    return s_disc_reason;
}

static void cancel_our_page(btlink *link)
{
    if (!link || !link->hci.ops) return;
    fire_cmd(link->hci, 0x0408, link->addr, 6);
    s_paging = 0;
}

static void page_gone(btlink *link)
{
    if (link && !link->connected && s_paging) cancel_our_page(link);
}

static int connect_paged(btlink *link, const unsigned char addr[6],
                         unsigned char psrm, unsigned clock_offset,
                         const unsigned char *link_key, unsigned char key_type,
                         char *name_inout, int name_max, int timeout_ms)
{
    unsigned char p[16];
    long t0, deadline;
    if (!link || !addr) return 0;
    memcpy(link->addr, addr, 6);
    reset_link_state(link);
    s_connect_fail = 0;
    s_disc_reason = 0;
    link->fresh_pair = (link_key == NULL);
    if (link_key) {
        memcpy(link->link_key, link_key, 16);
        link->key_type = key_type;
        link->have_key = 1;
    } else {
        link->have_key = 0;
    }
    if (name_inout && name_max > 0 && name_inout[0])
        snprintf(link->name, sizeof link->name, "%s", name_inout);
    else
        link->name[0] = 0;
    {
        unsigned char tp;
        unsigned tc;
        if (acl_track_page_params(addr, &tp, &tc)) {
            if (!psrm || psrm == 0x01) psrm = tp;
            if (!(clock_offset & 0x8000)) clock_offset = tc;
        }
    }
    if (s_pt_orig < 0) {
        unsigned char cc[16];
        int cc_len = 0;
        if (hci_cmd_sync(link->hci, 0x0C17, NULL, 0, cc, &cc_len, (int)sizeof cc) && cc_len >= 8)
            s_pt_orig = cc[6] | (cc[7] << 8);
        else
            s_pt_orig = 0;
    }
    {
        unsigned char pt[2] = { 0x00, 0x80 };
        (void)fire_cmd(link->hci, 0x0C18, pt, 2);
    }
    memcpy(p, addr, 6);
    put16(p + 6, 0xCC18);
    p[8] = (psrm && psrm <= 2) ? psrm : 0x01;
    p[9] = 0;
    if (clock_offset & 0x8000)
        put16(p + 10, clock_offset);
    else
        put16(p + 10, 0);
    p[12] = 1;
    if (!fire_cmd(link->hci, BTA_OP_CREATE_CONNECTION, p, 13))
        return 0;
    memcpy(s_page_addr, addr, 6);
    s_paging = 1;
    t0 = now_ms();
    deadline = t0 + (timeout_ms > 0 ? timeout_ms : 45000);
    while (now_ms() < deadline) {
        if (btlink_pump(link, 40) < 0) { page_gone(link); return 0; }
        if (!link->connected && link->retry_create && link->create_retries < 1) {
            long w;
            link->retry_create = 0;
            if (link->need_drop) {
                link->need_drop = 0;
                if (drop_known_handles(link) < 0) {
                    page_gone(link);
                    return 0;
                }
                if (!link->connected && !s_last_acl_handle)
                    cancel_our_page(link);
            }
            if (link->purge_fail) {
                page_gone(link);
                return 0;
            }
            w = now_ms() + 500;
            while (now_ms() < w) {
                if (btlink_pump(link, 40) < 0) { page_gone(link); return 0; }
            }
            link->create_retries++;
            if (!fire_cmd(link->hci, BTA_OP_CREATE_CONNECTION, p, 13))
                return 0;
            s_paging = 1;
            t0 = now_ms();
        } else if (!link->connected && link->retry_create && link->create_retries >= 1) {
            link->retry_create = 0;
            cancel_our_page(link);
            s_connect_fail = 0x0B;
            return 0;
        }
        if (btlink_abort_connect &&
            !(link->connected && btlink_press_is_for && btlink_press_is_for(link->addr)) &&
            btlink_abort_connect(link->addr)) {
            unsigned char dp[3];
            if (!link->connected) {
                cancel_our_page(link);
            } else {
                put16(dp, link->handle);
                dp[2] = 0x13;
                fire_cmd(link->hci, BTA_OP_DISCONNECT, dp, 3);
            }
            {
                long w = now_ms() + 300;
                while (now_ms() < w) if (btlink_pump(link, 40) < 0) break;
            }
            return 0;
        }
        if (!link->connected && link->cc_fail) {
            s_connect_fail = link->cc_fail;
            cancel_our_page(link);
            return 0;
        }
        if (link->connected && link->enc_on) {
            if (name_inout && name_max > 0 && link->name[0])
                snprintf(name_inout, (size_t)name_max, "%s", link->name);
            return 1;
        }
        if (!link->connected && now_ms() - t0 > 20000) {
            s_connect_fail = 0x04;
            cancel_our_page(link);
            return 0;
        }
        if (link->connected && now_ms() - link->t_conn > 25000) {
            return 0;
        }
    }
    if (!link->connected) {
        cancel_our_page(link);
        s_connect_fail = 0x04;
    }
    return 0;
}

int btlink_drop_handle(btlink *link, unsigned handle, int wait_ms)
{
    int rc;
    if (!link || !handle) return 0;
    rc = disconnect_handle(link, handle & 0x0FFF, wait_ms);
    if (s_last_acl_handle == (handle & 0x0FFF)) s_last_acl_handle = 0;
    return rc;
}

void btlink_disconnect(btlink *link)
{
    unsigned h;
    int i;
    if (!link) return;
    if (link->connected) {
        long w;
        chan *rc = link->hfp_scid ? chan_by_scid(link, link->hfp_scid) : NULL;
        if (rc && rc->st == CH_OPEN && hfp_close(&link->hfp)) {
            w = now_ms() + HFP_CLOSE_WAIT_MS;
            while (!hfp_closed(&link->hfp) && link->connected && now_ms() < w)
                if (btlink_pump(link, 20) < 0) break;
        }
        for (i = 0; i < BTLINK_CHAN_MAX; i++)
            if (link->ch[i].psm == BTLINK_PSM_AVCTP || link->ch[i].psm == BTLINK_PSM_AVCTP_BR)
                chan_disconnect(link, &link->ch[i]);
        for (i = 0; i < BTLINK_CHAN_MAX; i++) chan_disconnect(link, &link->ch[i]);
        w = now_ms() + DISC_RSP_WAIT_MS;
        while (link->disc_wait > 0 && link->connected && now_ms() < w)
            if (btlink_pump(link, 20) < 0) break;
    }
    link->disc_wait = 0;
    for (i = 0; i < BTLINK_CHAN_MAX; i++)
        chan_set_state(&link->ch[i], CH_CLOSED);
    last_handle_check();
    if (link->connected) {
        int rc;
        h = link->handle & 0x0FFF;
        rc = disconnect_handle(link, h, 2500);
        link->connected = 0;
        if (s_last_acl_handle == h) s_last_acl_handle = 0;
        s_close_confirmed = (rc == 1);
    }
    if (s_last_acl_handle) {
        h = s_last_acl_handle;
        s_last_acl_handle = 0;
        (void)disconnect_handle(link, h, 1500);
    }
}

static void info_exchange(btlink *link)
{
    static const unsigned types[2] = { 2, 3 };
    int i;
    if (link->info_done) return;
    link->info_done = 1;
    for (i = 0; i < 2; i++) {
        unsigned char r[2];
        long w;
        put16(r, types[i]);
        link->info_wait_id = next_sig_id(link);
        link->info_got = 0;
        if (!sig_send(link, L2SIG_INFO_REQ, link->info_wait_id, r, 2)) break;
        w = now_ms() + 1500;
        while (now_ms() < w && !link->info_got)
            if (btlink_pump(link, 20) < 0) return;
    }
    link->info_wait_id = 0;
}

unsigned btlink_chan_open(btlink *link, unsigned psm, int timeout_ms)
{
    chan *c;
    unsigned char r[4];
    long deadline;
    int sig_phase;
    if (!link || !btlink_is_up(link)) return 0;
    info_exchange(link);
    if (!btlink_is_up(link)) return 0;
    c = chan_free_slot(link);
    if (!c) {
        return 0;
    }
    {
        int i;
        sig_phase = (psm == BTLINK_PSM_AVDTP);
        for (i = 0; i < BTLINK_CHAN_MAX; i++)
            if (&link->ch[i] != c && link->ch[i].psm == psm && link->ch[i].st == CH_OPEN) sig_phase = 0;
    }
    memset(c, 0, sizeof *c);
    c->psm = psm;
    c->inbound = 0;
    c->scid = link->next_scid++;
    if (link->next_scid < 0x0040) link->next_scid = 0x0040;
    chan_set_state(c, CH_CONNECTING);
    put16(r, psm);
    put16(r + 2, c->scid);
    sig_send(link, L2SIG_CONN_REQ, next_sig_id(link), r, 4);
    deadline = now_ms() + (timeout_ms > 0 ? timeout_ms : 8000);
    while (now_ms() < deadline) {
        if (btlink_pump(link, 40) < 0) return 0;
        if (c->st == CH_OPEN) return c->scid;
        if (c->conn_pending && c->st == CH_CONNECTING && deadline < c->t_state + T_CHAN_PENDING + 2000)
            deadline = c->t_state + T_CHAN_PENDING + 2000;
        if (sig_phase) {
            int i;
            for (i = 0; i < BTLINK_CHAN_MAX; i++) {
                chan *in = &link->ch[i];
                if (in == c || !in->inbound || in->psm != psm) continue;
                if (in->st == CH_OPEN) {
                    if (c->st != CH_CLOSED) chan_disconnect(link, c);
                    return in->scid;
                }
                if (in->st == CH_CONFIG && c->st == CH_CLOSED) {
                    long w = now_ms() + 3000;
                    while (now_ms() < w && in->st == CH_CONFIG)
                        if (btlink_pump(link, 40) < 0) return 0;
                    if (in->st == CH_OPEN) return in->scid;
                }
            }
        }
        if (c->st == CH_CLOSED) return 0;
    }
    chan_disconnect(link, c);
    return 0;
}

void btlink_chan_close(btlink *link, unsigned scid)
{
    chan *c;
    if (!link) return;
    c = chan_by_scid(link, scid);
    if (!c) return;
    chan_disconnect(link, c);
}

int btlink_chan_is_open(const btlink *link, unsigned scid)
{
    const chan *c;
    if (!link) return 0;
    c = chan_by_scid((btlink *)link, scid);
    return c && c->st == CH_OPEN;
}

unsigned btlink_chan_find_inbound_other(const btlink *link, unsigned psm, unsigned not_scid)
{
    int i;
    if (!link) return 0;
    for (i = 0; i < BTLINK_CHAN_MAX; i++)
        if (link->ch[i].st == CH_OPEN && link->ch[i].psm == psm && link->ch[i].inbound &&
            link->ch[i].scid != not_scid)
            return link->ch[i].scid;
    return 0;
}

unsigned btlink_chan_find_inbound(const btlink *link, unsigned psm)
{
    int i;
    if (!link) return 0;
    for (i = 0; i < BTLINK_CHAN_MAX; i++)
        if (link->ch[i].st == CH_OPEN && link->ch[i].psm == psm && link->ch[i].inbound)
            return link->ch[i].scid;
    return 0;
}

unsigned btlink_chan_find_psm(const btlink *link, unsigned psm)
{
    int i;
    if (!link) return 0;
    for (i = 0; i < BTLINK_CHAN_MAX; i++) {
        if (link->ch[i].st == CH_OPEN && link->ch[i].psm == psm &&
            !link->ch[i].inbound)
            return link->ch[i].scid;
    }
    return 0;
}

void btlink_chan_close_psm(btlink *link, unsigned psm)
{
    int i;
    if (!link) return;
    for (i = 0; i < BTLINK_CHAN_MAX; i++) {
        if (link->ch[i].st != CH_CLOSED && link->ch[i].psm == psm) {
            btlink_chan_close(link, link->ch[i].scid);
        }
    }
}

void btlink_close_inbound_sdp(btlink *link)
{
    int i;
    if (!link) return;
    for (i = 0; i < BTLINK_CHAN_MAX; i++) {
        if (link->ch[i].st != CH_CLOSED &&
            link->ch[i].psm == BTLINK_PSM_SDP && link->ch[i].inbound) {
            btlink_chan_close(link, link->ch[i].scid);
        }
    }
}

int btlink_l2_send(btlink *link, unsigned scid, const unsigned char *d, int len)
{
    chan *c;
    if (!link) return 0;
    c = chan_by_scid(link, scid);
    if (!c || c->st != CH_OPEN) return 0;
    return l2_send_frame(link, c->dcid, d, len);
}

void btlink_set_inbound_rx(btlink *link, unsigned psm, btlink_rx_fn fn, void *ud)
{
    if (!link) return;
    link->in_rx_psm = psm;
    link->in_rx = fn;
    link->in_rx_ud = ud;
}

static void replay_early(btlink *link, unsigned scid, btlink_rx_fn fn, void *ud)
{
    int i, k = 0;
    for (i = 0; i < link->n_early; i++) {
        if (link->early[i].scid == scid) {
            fn(ud, scid, link->early[i].d, link->early[i].len);
        } else {
            link->early[k++] = link->early[i];
        }
    }
    link->n_early = k;
}

void btlink_set_cfg_timeout(btlink *link, long ms)
{
    if (link) link->cfg_timeout_ms = ms;
}

void btlink_set_rx(btlink *link, unsigned scid, btlink_rx_fn fn, void *ud)
{
    chan *c;
    if (!link) return;
    c = chan_by_scid(link, scid);
    if (!c) return;
    c->rx = fn;
    c->rx_ud = ud;
    if (fn && link->n_early) replay_early(link, scid, fn, ud);
}

int btlink_wait_rx(btlink *link, unsigned scid, unsigned char *out, int max,
                   int timeout_ms)
{
    chan *c;
    long deadline;
    if (!link || !out || max <= 0) return 0;
    c = chan_by_scid(link, scid);
    if (!c || c->st != CH_OPEN) return 0;
    c->wait_buf = out;
    c->wait_max = max;
    c->wait_len = 0;
    c->wait_armed = 1;
    deadline = now_ms() + (timeout_ms > 0 ? timeout_ms : 3000);
    while (now_ms() < deadline) {
        if (btlink_pump(link, 40) < 0) break;
        if (!c->wait_armed) {
            int n = c->wait_len;
            c->wait_buf = NULL;
            return n;
        }
    }
    c->wait_armed = 0;
    c->wait_buf = NULL;
    return 0;
}

int btlink_media_rebind_due(btlink *link, unsigned scid)
{
    int i;
    if (!link || !scid) return 0;
    for (i = 0; i < BTLINK_CHAN_MAX; i++) {
        chan *c = &link->ch[i];
        if (c->st != CH_OPEN || c->scid != scid || !c->rebind_at || c->reconf_wait) continue;
        if (now_ms() < c->rebind_at) return 0;
        c->rebind_at = 0;
        return 1;
    }
    return 0;
}

unsigned btlink_chan_peer_mtu(const btlink *link, unsigned scid)
{
    int i;
    if (!link) return 0;
    for (i = 0; i < BTLINK_CHAN_MAX; i++)
        if (link->ch[i].st != CH_CLOSED && link->ch[i].scid == scid)
            return link->ch[i].peer_mtu;
    return 0;
}

int btlink_l2_send_media(btlink *link, unsigned scid, const unsigned char *d, int len)
{
    int r;
    if (!link) return 0;
    link->tx_is_media = 1;
    r = btlink_l2_send(link, scid, d, len);
    link->tx_is_media = 0;
    return r;
}

long btlink_ms_since_credit(const btlink *link)
{
    if (!link || !link->pool.cred_evt || link->pool.outstanding <= 0) return 0;
    return now_ms() - link->pool.last_credit_ms;
}

long btlink_acl_gap_avg(const btlink *link)
{
    return link ? link->pool.gap_avg : 0;
}

long btlink_tx_dropped(const btlink *link)
{
    return link ? (long)link->pool.media_dropped : 0;
}

int btlink_tx_queue_max(void)
{
    return MEDIA_Q_MAX;
}

int btlink_media_cap(const btlink *link)
{
    return link && link->media_cap > 0 ? link->media_cap : MEDIA_Q_DEFAULT;
}

void btlink_set_media_cap(btlink *link, int n)
{
    if (!link) return;
    if (n < BTA_QUEUE_FLOOR_PKTS) n = BTA_QUEUE_FLOOR_PKTS;
    if (n > MEDIA_Q_MAX) n = MEDIA_Q_MAX;
    link->media_cap = n;
}

void btlink_set_media_pace(btlink *link, long ms_per_packet)
{
    if (link) link->media_dur_ms = ms_per_packet;
}

void btlink_tx_counters(const btlink *link, unsigned long *sent, unsigned long *credits,
                        int *limit)
{
    if (!link) return;
    if (sent) *sent = link->pool.sent;
    if (credits) *credits = link->pool.cred_evt + link->pool.cred_fb;
    if (limit) *limit = link->pool.limit;
}

int btlink_tx_backlog(const btlink *link)
{
    return link ? link->txq_n : 0;
}

int btlink_media_trim(btlink *link, int keep)
{
    int n = 0, k;
    if (!link) return 0;
    if (keep < 0) keep = 0;
    while (link->txq_media > keep) {
        for (k = 0; k < link->txq_n; k++)
            if (link->txq[(link->txq_head + k) % TXQ_MAX].media) break;
        if (k == link->txq_n) break;
        txq_remove(link, k);
        n++;
    }
    return n;
}

static int avrcp_open(const btlink *link)
{
    int i;
    if (!link || !link->avrcp_scid) return 0;
    for (i = 0; i < BTLINK_CHAN_MAX; i++)
        if (link->ch[i].scid == link->avrcp_scid && link->ch[i].st == CH_OPEN) return 1;
    return 0;
}

void btlink_avrcp_set_volume(btlink *link, int vol)
{
    unsigned char r[32];
    int n;
    if (!link) return;
    if (vol < 0) vol = 0;
    if (vol > 127) vol = 127;
    if (!avrcp_open(link)) {
        link->avrcp.volume = vol;
        link->avrcp.key_pending = 0;
        return;
    }
    link->avrcp.now_ms = now_ms();
    n = avrcp_build_set_volume(&link->avrcp, vol, r, (int)sizeof r);
    avrcp_send(link, r, n);
    n = avrcp_build_volume_changed(&link->avrcp, r, (int)sizeof r);
    avrcp_send(link, r, n);
}

void btlink_avrcp_key_flush(btlink *link)
{
    if (!link) return;
    link->avrcp.now_ms = now_ms();
    if (!avrcp_key_due(&link->avrcp)) return;
    btlink_avrcp_set_volume(link, link->avrcp.volume);
}

int btlink_avrcp_volume(btlink *link, int *changed)
{
    if (changed) *changed = 0;
    if (!link) return -1;
    if (changed && link->avrcp.changed) {
        *changed = 1;
        link->avrcp.changed = 0;
    }
    return link->avrcp.volume;
}

int btlink_avrcp_state(const btlink *link)
{
    int st = 0;
    if (!link) return 0;
    if (avrcp_open(link)) st |= 1;
    if (link->avrcp.remote_abs) st |= 2;
    if (link->avrcp.ct_registered || link->avrcp.notify_label >= 0) st |= 4;
    if (link->avrcp.sink_renders) st |= 8;
    if (avrcp_reported(&link->avrcp)) st |= 1;
    return st;
}

int btlink_avrcp_battery(const btlink *link)
{
    return link ? link->avrcp.battery : -1;
}

int btlink_hfp_battery_src(const btlink *link)
{
    return link && link->hfp.battery >= 0 ? link->hfp.battery_src : 0;
}

int btlink_hfp_battery(const btlink *link)
{
    return link ? link->hfp.battery : -1;
}

int btlink_avrcp_requery(btlink *link)
{
    unsigned char r[32];
    int n;
    if (!link || !avrcp_open(link) || link->avrcp.vol_refused) return 0;
    n = avrcp_build_register_volume(&link->avrcp, r, (int)sizeof r);
    avrcp_send(link, r, n);
    return n > 0;
}

void btlink_avrcp_stats(const btlink *link, unsigned long *cmds, unsigned long *rsps,
                        unsigned long *reports, int *refused)
{
    if (cmds) *cmds = link ? link->avrcp.rx_cmds : 0;
    if (rsps) *rsps = link ? link->avrcp.rx_rsps : 0;
    if (reports) *reports = link ? link->avrcp.vol_reports : 0;
    if (refused) *refused = link ? link->avrcp.vol_refused : 0;
}

int btlink_avrcp_headset_moves(const btlink *link)
{
    return link ? link->avrcp.vol_from_headset : 0;
}

void btlink_avrcp_seek_volume(btlink *link, int on)
{
    if (link) link->avrcp.seek_vol = on != 0;
}

void btlink_link_quality(const btlink *link, int *rssi, int *lq)
{
    if (rssi) *rssi = link ? link->rssi : 127;
    if (lq) *lq = link ? link->lq : -1;
}

int btlink_avrcp_connect(btlink *link)
{
    if (!link) return 0;
    if (avrcp_open(link)) return 1;
    link->avrcp_scid = 0;
    return btlink_chan_open(link, BTLINK_PSM_AVCTP, 4000) != 0;
}

int btlink_last_close_confirmed(void)
{
    return s_close_confirmed;
}

int btlink_own_acl_pending(void)
{
    last_handle_check();
    return s_last_acl_handle != 0;
}

int btlink_connect(btlink *link, const unsigned char addr[6],
                   unsigned char psrm, unsigned clock_offset,
                   const unsigned char *link_key, unsigned char key_type,
                   char *name_inout, int name_max, int timeout_ms)
{
    int r;
    if (!link || !addr) return 0;
    if (bta_block_has(addr)) {
        return 0;
    }
    hci_scan_pause_page(link->hci, "connect");
    r = connect_paged(link, addr, psrm, clock_offset, link_key, key_type, name_inout, name_max, timeout_ms);
    hci_scan_resume(link->hci);
    return r;
}

void btlink_release(hci_t hci)
{
    unsigned char p[6];
    if (!hci.ops || !hci.ops->cmd) return;
    (void)fire_cmd(hci, BTA_OP_INQUIRY_CANCEL, NULL, 0);
    if (s_paging) {
        (void)fire_cmd(hci, 0x0408, s_page_addr, 6);
        s_paging = 0;
    }
    last_handle_check();
    if (s_last_acl_handle) {
        put16(p, s_last_acl_handle);
        p[2] = 0x13;
        (void)fire_cmd(hci, BTA_OP_DISCONNECT, p, 3);
        s_last_acl_handle = 0;
    }
    if (s_ps_held) {
        s_ps_held = 0;
        if (s_ps_old >= 0 && !(s_ps_old & 0x02)) {
            p[0] = (unsigned char)s_ps_old;
            (void)fire_cmd(hci, BTA_OP_WRITE_SCAN_ENABLE, p, 1);
        }
    }
    if (s_pt_orig > 0 && s_pt_orig != 0x8000) {
        put16(p, (unsigned)s_pt_orig);
        (void)fire_cmd(hci, 0x0C18, p, 2);
    }
    usleep(100 * 1000);
}
