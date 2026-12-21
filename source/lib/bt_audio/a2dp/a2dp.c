/* Bluetooth audio for AniketosHEN.
 * Ported from HearBridge-PS5 (https://github.com/X-F1REBALL-X/HearBridge-PS5),
 * Copyright (C) 2026 X-F1REBALL-X, licensed under GPL-3.0-or-later. */
#include "bta_paths.h"
#include "a2dp.h"
#include "blocklist.h"
#include "rejoin.h"
#include "devclass.h"
#include "utf8.h"
#include "hci_cmd.h"
#include "acl_track.h"
#include "util.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum {
    HCI_OP_ACCEPT_CONNECTION_REQUEST = 0x0409,
    HCI_OP_REMOTE_NAME_CANCEL = 0x041A,
    HCI_OP_READ_INQUIRY_MODE = 0x0C44
};

enum {
    HCI_EV_INQUIRY_COMPLETE = 0x01,
    HCI_EV_INQUIRY_RESULT = 0x02,
    HCI_EV_CONNECTION_COMPLETE = 0x03,
    HCI_EV_CONNECTION_REQUEST = 0x04,
    HCI_EV_DISCONNECTION_COMPLETE = 0x05,
    HCI_EV_AUTHENTICATION_COMPLETE = 0x06,
    HCI_EV_REMOTE_NAME_REQUEST_COMPLETE = 0x07,
    HCI_EV_ENCRYPTION_CHANGE = 0x08,
    HCI_EV_COMMAND_STATUS = 0x0F,
    HCI_EV_PIN_CODE_REQUEST = 0x16,
    HCI_EV_LINK_KEY_REQUEST = 0x17,
    HCI_EV_LINK_KEY_NOTIFICATION = 0x18,
    HCI_EV_INQUIRY_RESULT_WITH_RSSI = 0x22,
    HCI_EV_EXTENDED_INQUIRY_RESULT = 0x2F,
    HCI_EV_IO_CAPABILITY_REQUEST = 0x31,
    HCI_EV_IO_CAPABILITY_RESPONSE = 0x32,
    HCI_EV_USER_CONFIRMATION_REQUEST = 0x33
};

enum {
    HCI_STATUS_SUCCESS = 0x00,
    HCI_STATUS_ACL_CONNECTION_EXISTS = 0x0B,
    HCI_LINK_TYPE_ACL = 0x01
};

#define HEADSET_INI BTA_STATE_DIR "/headset.ini"
#define T_PAIR_CONN_MS 8000
#define T_PAIR_SETUP_MS 10000
#define INQ_START_TRIES 6
#define INQ_LENGTH_SLOTS_MAX 0x30

struct a2dp_session {
    hci_t hci;
    unsigned char bdaddr[6];
    int have_addr;
    int inquiry_seconds;
};

int (*a2dp_inquiry_abort)(void);
void (*a2dp_inquiry_progress)(const a2dp_inq_dev *devs, int n);
long a2dp_scan_deadline_ms;
int a2dp_scan_evmask_sent;
int a2dp_pair_keep_acl;

static int s_inq_active;
static int s_name_active;
static unsigned char s_name_addr[6];
static int s_inq_events;
static int s_inq_skipped;
static unsigned s_inq_turn;

static int inquiry_aborted(void)
{
    return a2dp_inquiry_abort && a2dp_inquiry_abort();
}

static int past_deadline(void)
{
    return a2dp_scan_deadline_ms && now_ms() >= a2dp_scan_deadline_ms;
}

static int cod_audio_likely(uint32_t cod)
{
    unsigned major = (cod >> 8) & 0x1F;
    unsigned services = (cod >> 13) & 0x7FF;

    return (major == 4) || (services & (1u << 8));
}

static void eir_name(const unsigned char *eir, int eir_len, char *name, int name_max)
{
    int i = 0;

    if (!name || name_max < 2) return;
    name[0] = 0;
    while (i + 1 < eir_len) {
        int len = eir[i];
        int type;

        if (len == 0) break;
        if (i + 1 + len > eir_len) break;
        type = eir[i + 1];
        if ((type == 0x08 || type == 0x09) && len >= 2) {
            bta_utf8_copy(name, (size_t)name_max, (const char *)eir + i + 2, (size_t)(len - 1));
            return;
        }
        i += 1 + len;
    }
}

static int same_addr(const unsigned char a[6], const unsigned char b[6])
{
    return memcmp(a, b, 6) == 0;
}

static a2dp_inq_dev *find_or_add(a2dp_inq_dev *out, int max, int *n,
                                 const unsigned char addr[6])
{
    int i;

    for (i = 0; i < *n; i++) {
        if (same_addr(out[i].addr, addr)) return &out[i];
    }
    if (*n >= max) return NULL;
    memset(&out[*n], 0, sizeof out[*n]);
    memcpy(out[*n].addr, addr, 6);
    return &out[(*n)++];
}

static void ingest_rec(a2dp_inq_dev *out, int max, int *n,
                       const unsigned char *rec, int have_rssi,
                       const unsigned char *eir, int eir_len)
{
    a2dp_inq_dev *d;
    uint32_t cod;

    d = find_or_add(out, max, n, rec);
    if (!d) return;
    d->psrm = rec[6];
    d->clock_offset = (((unsigned)rec[11] | ((unsigned)rec[12] << 8)) & 0x7FFF) | 0x8000;
    cod = (uint32_t)rec[8] | (uint32_t)rec[9] << 8 | (uint32_t)rec[10] << 16;
    d->cod = cod;
    d->audio_likely = cod_audio_likely(cod);
    if (have_rssi) {
        d->rssi = (int8_t)rec[13];
        d->have_rssi = 1;
    }
    if (eir && eir_len > 0 && !d->name[0])
        eir_name(eir, eir_len, d->name, A2DP_NAME_MAX);
}

static void drain_acl(hci_t hci)
{
    unsigned char junk[HCI_PKT_MAX];

    if (!hci.ops || !hci.ops->next_acl) return;
    while (hci.ops->next_acl(hci.ctx, junk, (int)sizeof junk) > 0) { }
}

static void name_req_cancel(hci_t hci, const unsigned char addr[6])
{
    unsigned char ev[HCI_PKT_MAX];
    long deadline;
    int done = 0;

    s_name_active = 0;
    (void)hci_cmd_sync(hci, HCI_OP_REMOTE_NAME_CANCEL, addr, 6, NULL, NULL, 0);
    deadline = now_ms() + 1000;
    while (now_ms() < deadline && !done) {
        int nEv;

        if (hci.ops->pump(hci.ctx, 30) < 0) return;
        while ((nEv = hci.ops->next_event(hci.ctx, ev, (int)sizeof ev)) > 0) {
            if (ev[0] == HCI_EV_REMOTE_NAME_REQUEST_COMPLETE && nEv >= 9 &&
                same_addr(ev + 3, addr)) {
                done = 1;
                break;
            }
        }
        drain_acl(hci);
    }
}

static void fetch_names(a2dp_session *s, a2dp_inq_dev *devs, int n)
{
    int order[A2DP_INQ_MAX];
    int i, j, left;
    hci_t hci = s->hci;

    if (n > A2DP_INQ_MAX) n = A2DP_INQ_MAX;
    for (i = 0; i < n; i++) order[i] = i;
    for (i = 0; i < n; i++) {
        for (j = i + 1; j < n; j++) {
            const a2dp_inq_dev *a = &devs[order[i]], *b = &devs[order[j]];
            const int ra = bta_dev_rank_class(a->cod), rb = bta_dev_rank_class(b->cod);
            int better = 0;

            if (ra != rb) {
                if (ra < 0) better = rb >= 0;
                else if (rb >= 0) better = rb < ra;
            } else if (a->have_rssi && b->have_rssi) {
                better = b->rssi > a->rssi;
            }
            if (better) {
                int t = order[i];
                order[i] = order[j];
                order[j] = t;
            }
        }
    }

    left = 0;
    for (i = 0; i < n && left < 6 && !inquiry_aborted() && !past_deadline(); i++) {
        a2dp_inq_dev *d = &devs[order[i]];
        unsigned char p[10];
        long deadline;
        unsigned char ev[HCI_PKT_MAX];
        int got = 0;

        if (d->name[0]) continue;
        if (!d->audio_likely || bta_dev_rank_class(d->cod) < 0) continue;
        ++left;

        memcpy(p, d->addr, 6);
        p[6] = 0x01;
        p[7] = 0x00;
        p[8] = 0x00;
        p[9] = 0x00;
        if (!hci_cmd_status(hci, BTA_OP_REMOTE_NAME_REQ, p, 10)) {
            continue;
        }
        s_name_active = 1;
        memcpy(s_name_addr, d->addr, 6);

        deadline = now_ms() + 2000;
        if (a2dp_scan_deadline_ms && deadline > a2dp_scan_deadline_ms)
            deadline = a2dp_scan_deadline_ms;
        while (now_ms() < deadline && !got) {
            int nEv, pr;

            if (inquiry_aborted()) {
                s_name_active = 0;
                (void)hci.ops->cmd(hci.ctx, HCI_OP_REMOTE_NAME_CANCEL, d->addr, 6);
                return;
            }
            pr = hci.ops->pump(hci.ctx, 50);
            if (pr < 0) {
                s_name_active = 0;
                return;
            }
            while ((nEv = hci.ops->next_event(hci.ctx, ev, (int)sizeof ev)) > 0) {
                if (ev[0] == HCI_EV_REMOTE_NAME_REQUEST_COMPLETE && nEv >= 9 &&
                    same_addr(ev + 3, d->addr)) {
                    if (ev[2] == 0 && nEv > 9) {
                        bta_utf8_copy(d->name, A2DP_NAME_MAX, (const char *)ev + 9,
                                     (size_t)(nEv - 9));
                        if (a2dp_inquiry_progress) a2dp_inquiry_progress(devs, n);
                    }
                    got = 1;
                    s_name_active = 0;
                    break;
                }
            }
            drain_acl(hci);
        }
        if (!got) {
            name_req_cancel(hci, d->addr);
        }
    }
}

a2dp_session *a2dp_open(hci_t hci, const a2dp_open_opts *opts)
{
    a2dp_session *s;
    unsigned char cc[64];
    int cc_len = 0;
    static const unsigned char one[1] = { 1 };
    static const unsigned char event_mask[8] = {
        0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xBF, 0x7D
    };

    s = calloc(1, sizeof *s);
    if (!s) return NULL;
    s->hci = hci;
    s->inquiry_seconds = opts && opts->inquiry_seconds > 0 ? opts->inquiry_seconds : 12;

    if (!hci_cmd_sync(hci, BTA_OP_READ_BUFFER_SIZE, NULL, 0, cc, &cc_len, (int)sizeof cc)
        || cc_len < 13) {
        free(s);
        return NULL;
    }

    (void)hci_cmd_sync(hci, BTA_OP_SET_EVENT_MASK, event_mask, 8, cc, &cc_len, (int)sizeof cc);

    if (!hci_cmd_sync(hci, BTA_OP_READ_SSP_MODE, NULL, 0, cc, &cc_len, (int)sizeof cc)
        || cc_len < 7 || cc[6] != 1) {
        (void)hci_cmd_sync(hci, BTA_OP_WRITE_SSP_MODE, one, 1, cc, &cc_len, (int)sizeof cc);
    }

    if (hci_cmd_sync(hci, BTA_OP_READ_BD_ADDR, NULL, 0, cc, &cc_len, (int)sizeof cc)
        && cc_len >= 12) {
        memcpy(s->bdaddr, cc + 6, 6);
        s->have_addr = 1;
    }

    return s;
}

void a2dp_close(a2dp_session *s)
{
    if (!s) return;
    free(s);
}

int a2dp_controller_ok(const a2dp_session *s)
{
    return s && s->have_addr;
}

int a2dp_local_addr(const a2dp_session *s, unsigned char out[6])
{
    if (!s || !s->have_addr || !out) return 0;
    memcpy(out, s->bdaddr, 6);
    return 1;
}

static void ingest_result_event(a2dp_inq_dev *out, int max, int *n,
                                const unsigned char *ev, int nEv)
{
    int num, i;
    const int with_rssi = ev[0] == HCI_EV_INQUIRY_RESULT_WITH_RSSI;
    const int per = 14;
    const unsigned char *p = ev + 3;

    if (nEv < 3) return;
    num = ev[2];
    if (num <= 0 || 3 + num * per > nEv) return;
    for (i = 0; i < num; i++) {
        unsigned char rec[14];
        const unsigned char *q;

        memcpy(rec, p + i * 6, 6);
        rec[6] = p[num * 6 + i];
        rec[7] = 0;
        if (with_rssi) {
            q = p + num * 8 + i * 3;
            memcpy(rec + 8, q, 3);
            q = p + num * 11 + i * 2;
            rec[11] = q[0];
            rec[12] = q[1];
            rec[13] = p[num * 13 + i];
        } else {
            q = p + num * 9 + i * 3;
            memcpy(rec + 8, q, 3);
            q = p + num * 12 + i * 2;
            rec[11] = q[0];
            rec[12] = q[1];
            rec[13] = 0;
        }
        ingest_rec(out, max, n, rec, with_rssi, NULL, 0);
    }
}

static int inquiry_event(a2dp_inq_dev *out, int max, int *n,
                         const unsigned char *ev, int nEv)
{
    if (ev[0] == HCI_EV_INQUIRY_COMPLETE) {
        s_inq_active = 0;
        return 1;
    }
    if (ev[0] == HCI_EV_INQUIRY_RESULT || ev[0] == HCI_EV_INQUIRY_RESULT_WITH_RSSI)
        ingest_result_event(out, max, n, ev, nEv);
    else if (ev[0] == HCI_EV_EXTENDED_INQUIRY_RESULT && nEv >= 17 && ev[2] >= 1)
        ingest_rec(out, max, n, ev + 3, 1, ev + 17, nEv - 17);
    return 0;
}

static int inquiry_listen(hci_t hci, a2dp_inq_dev *out, int max, int *n,
                          int ms, int *status_out, unsigned want_op)
{
    unsigned char ev[HCI_PKT_MAX];
    long until = now_ms() + ms;

    while (now_ms() < until) {
        int nEv;

        if (inquiry_aborted()) return 3;
        if (hci.ops->pump(hci.ctx, 50) < 0) return -1;
        while ((nEv = hci.ops->next_event(hci.ctx, ev, (int)sizeof ev)) > 0) {
            int before, done;

            s_inq_events++;
            if (want_op && status_out && ev[0] == HCI_EV_COMMAND_STATUS && nEv >= 6 &&
                ((unsigned)ev[4] | ((unsigned)ev[5] << 8)) == want_op) {
                *status_out = ev[2];
                return 2;
            }
            before = *n;
            done = inquiry_event(out, max, n, ev, nEv);
            if (*n != before && a2dp_inquiry_progress) a2dp_inquiry_progress(out, *n);
            if (done) return 1;
        }
        drain_acl(hci);
    }
    return 0;
}

static int inquiry_once(a2dp_session *s, a2dp_inq_dev *out, int max, int *nfound)
{
    unsigned char inq[5], cc[16];
    int cc_len = 0, seconds, length_slots, attempt, started = 0;
    int old_mode = -1, n = 0, r;
    hci_t hci;

    if (!s || !out || max <= 0 || !nfound) return 0;
    *nfound = 0;
    hci = s->hci;
    if (!hci.ops || !hci.ctx) return 0;

    seconds = s->inquiry_seconds;
    length_slots = (int)((seconds * 100 + 64) / 128);
    if (a2dp_scan_deadline_ms) {
        int fit = bta_scan_slots_left(a2dp_scan_deadline_ms, now_ms());
        if (fit < 1) {
            s_inq_skipped = 1;
            return 1;
        }
        if (length_slots > fit) length_slots = fit;
    }
    if (length_slots < 1) length_slots = 1;
    if (length_slots > INQ_LENGTH_SLOTS_MAX) length_slots = INQ_LENGTH_SLOTS_MAX;

    inq[0] = 0x33;
    inq[1] = 0x8B;
    inq[2] = 0x9E;
    inq[3] = (unsigned char)length_slots;
    inq[4] = 0x00;

    if (hci_cmd_sync(hci, HCI_OP_READ_INQUIRY_MODE, NULL, 0, cc, &cc_len, (int)sizeof cc) &&
        cc_len >= 7)
        old_mode = cc[6];

    for (attempt = 1; attempt <= INQ_START_TRIES && !started; attempt++) {
        int st = -1;

        if (!hci.ops->cmd(hci.ctx, BTA_OP_INQUIRY, inq, 5)) {
            goto fail;
        }
        r = inquiry_listen(hci, out, max, &n, 2500, &st, BTA_OP_INQUIRY);
        if (r < 0) goto lost;
        if (r == 3) {
            started = 1;
            goto aborted;
        }
        if (r == 2 && st == 0) {
            started = 1;
            break;
        }
        if (r == 0 && n > 0) {
            started = 1;
            break;
        }
        if (r == 2 || r == 0) {
            r = inquiry_listen(hci, out, max, &n, 1000 + attempt * 1000, NULL, 0);
            if (r < 0) goto lost;
            if (r == 3) goto aborted;
        }
    }
    if (!started) {
        if (!(n > 0)) goto fail;
    } else {
        s_inq_active = 1;
        {
            long lim = length_slots * 1280L + 3000;
            if (a2dp_scan_deadline_ms) {
                long cap = a2dp_scan_deadline_ms + 500 - now_ms();
                if (cap < 500) cap = 500;
                if (lim > cap) lim = cap;
            }
            r = inquiry_listen(hci, out, max, &n, (int)lim, NULL, 0);
        }
        if (r < 0) goto lost;
        if (r == 3) goto aborted;
        if (r == 0) {
            hci_cmd_sync(hci, BTA_OP_INQUIRY_CANCEL, NULL, 0, NULL, NULL, 0);
            s_inq_active = 0;
            (void)inquiry_listen(hci, out, max, &n, 1000, NULL, 0);
        }
    }

    if (old_mode >= 0 && old_mode != 2) {
        unsigned char m = (unsigned char)old_mode;
        (void)hci_cmd_sync(hci, BTA_OP_WRITE_INQUIRY_MODE, &m, 1, NULL, NULL, 0);
    }

    if (n > 0) fetch_names(s, out, n);
    *nfound = n;
    return 1;

aborted:
    if (started) {
        long w;
        hci_cmd_sync(hci, BTA_OP_INQUIRY_CANCEL, NULL, 0, NULL, NULL, 0);
        s_inq_active = 0;
        w = now_ms() + 500;
        while (now_ms() < w) {
            unsigned char ev[HCI_PKT_MAX];
            if (hci.ops->pump(hci.ctx, 40) < 0) break;
            while (hci.ops->next_event(hci.ctx, ev, (int)sizeof ev) > 0) { }
            drain_acl(hci);
        }
    }
    if (old_mode >= 0 && old_mode != 2) {
        unsigned char m = (unsigned char)old_mode;
        (void)hci_cmd_sync(hci, BTA_OP_WRITE_INQUIRY_MODE, &m, 1, NULL, NULL, 0);
    }
    *nfound = n;
    return 1;

lost:
    if (started) hci.ops->cmd(hci.ctx, BTA_OP_INQUIRY_CANCEL, NULL, 0);
    s_inq_active = 0;
fail:
    if (old_mode >= 0 && old_mode != 2) {
        unsigned char m = (unsigned char)old_mode;
        hci.ops->cmd(hci.ctx, BTA_OP_WRITE_INQUIRY_MODE, &m, 1);
    }
    return 0;
}

static int inquiry_scan_off(a2dp_session *s, a2dp_inq_dev *out, int max, int *nfound)
{
    int ok;

    s_inq_events = 0;
    s_inq_skipped = 0;
    ok = inquiry_once(s, out, max, nfound);
    if (ok && *nfound == 0 && s_inq_events <= 3 && !s_inq_skipped &&
        !inquiry_aborted() && s && s->hci.ops) {
        static const unsigned char csr_mask[8] = {
            0xFF, 0xFF, 0xFB, 0xFF, 0x07, 0xF8, 0xBF, 0x3D
        };
        unsigned char mode1 = 1;

        if (!a2dp_scan_evmask_sent) {
            a2dp_scan_evmask_sent = 1;
            (void)hci_cmd_sync(s->hci, BTA_OP_SET_EVENT_MASK, csr_mask, 8, NULL, NULL, 0);
            (void)hci_cmd_sync(s->hci, BTA_OP_WRITE_INQUIRY_MODE, &mode1, 1, NULL, NULL, 0);
        }
        if (s->hci.ops->diag) s->hci.ops->diag(s->hci.ctx);
        s_inq_events = 0;
        ok = inquiry_once(s, out, max, nfound);
    }
    return ok;
}

static int prefer_set(const unsigned char prefer[6])
{
    int i;

    if (!prefer) return 0;
    for (i = 0; i < 6; i++) if (prefer[i]) return 1;
    return 0;
}

void a2dp_rank_log_reset(void)
{
}

int a2dp_rank_sinks(const a2dp_inq_dev *found, int n,
                    const unsigned char prefer_addr[6], int *order, int max)
{
    int i, j, cnt = 0, rk[A2DP_INQ_MAX];
    int prefer = prefer_set(prefer_addr);

    if (!found || n <= 0 || !order || max <= 0) return 0;
    if (n > A2DP_INQ_MAX) n = A2DP_INQ_MAX;
    for (i = 0; i < n && cnt < max; i++) {
        int r = bta_dev_rank(found[i].cod, found[i].name);

        if (r < 0) continue;
        if (prefer && same_addr(found[i].addr, prefer_addr))
            r = -2;
        rk[cnt] = r;
        order[cnt++] = i;
    }
    for (i = 1; i < cnt; i++) {
        for (j = i; j > 0; j--) {
            const a2dp_inq_dev *x = &found[order[j]], *y = &found[order[j - 1]];
            int better = rk[j] < rk[j - 1] ||
                (rk[j] == rk[j - 1] && x->have_rssi && y->have_rssi &&
                 x->rssi > y->rssi);
            int t;

            if (!better) break;
            t = order[j];
            order[j] = order[j - 1];
            order[j - 1] = t;
            t = rk[j];
            rk[j] = rk[j - 1];
            rk[j - 1] = t;
        }
    }
    return cnt;
}

int a2dp_pick_sink(const a2dp_inq_dev *found, int n,
                   const unsigned char prefer_addr[6])
{
    int order[A2DP_INQ_MAX];

    return a2dp_rank_sinks(found, n, prefer_addr, order, A2DP_INQ_MAX) > 0
           ? order[0] : -1;
}

static void fire_cmd(hci_t hci, unsigned op, const void *params, int plen)
{
    if (hci.ops && hci.ops->cmd)
        hci.ops->cmd(hci.ctx, op, params, plen);
}

static int save_headset_ini(const a2dp_pair_result *r)
{
    FILE *f;
    char astr[18];
    int i;

    f = fopen(HEADSET_INI, "w");
    if (!f) {
        return 0;
    }
    hci_addr_str(r->addr, astr);
    fprintf(f, "addr=%s\n", astr);
    fprintf(f, "name=%s\n", r->name[0] ? r->name : "");
    fprintf(f, "cod=%06x\n", (unsigned)r->cod);
    fprintf(f, "key_type=%u\n", (unsigned)r->key_type);
    fprintf(f, "key=");
    for (i = 0; i < 16; i++) fprintf(f, "%02x", r->link_key[i]);
    fprintf(f, "\n");
    fclose(f);
    return 1;
}

static void pair_accept(hci_t hci, const unsigned char addr[6])
{
    unsigned char params[7];

    memcpy(params, addr, 6);
    params[6] = 0x00;
    fire_cmd(hci, HCI_OP_ACCEPT_CONNECTION_REQUEST, params, 7);
    acl_track_request_clear(addr);
}

static int pair_paged(a2dp_session *s, const a2dp_inq_dev *target, a2dp_pair_result *out)
{
    hci_t hci;
    unsigned char p[32];
    unsigned char ev[HCI_PKT_MAX];
    long t0, deadline;
    int connected = 0, auth_ok = 0, enc_on = 0, key_ok = 0;
    int auth_sent = 0, enc_sent = 0;
    int handle = -1;
    long t_conn = 0;
    unsigned char link_key[16];
    unsigned char key_type = 0;
    int rc = 0;
    int inbound = 0, io_replied = 0, io_resp = 0;

    if (!s || !target || !out) return 0;
    memset(out, 0, sizeof *out);
    memcpy(out->addr, target->addr, 6);
    out->cod = target->cod;
    out->handle = -1;
    if (target->name[0])
        snprintf(out->name, sizeof out->name, "%s", target->name);

    hci = s->hci;
    if (!hci.ops || !hci.ctx) return 0;

    {
        long w;

        if (s_inq_active) {
            (void)hci_cmd_sync(hci, BTA_OP_INQUIRY_CANCEL, NULL, 0, NULL, NULL, 0);
            s_inq_active = 0;
        }
        if (s_name_active) {
            (void)hci_cmd_sync(hci, HCI_OP_REMOTE_NAME_CANCEL, s_name_addr, 6, NULL, NULL, 0);
            s_name_active = 0;
        }
        w = now_ms() + 300;
        while (now_ms() < w) {
            if (hci.ops->pump(hci.ctx, 30) < 0) break;
            while (hci.ops->next_event(hci.ctx, ev, (int)sizeof ev) > 0) { }
            drain_acl(hci);
        }
    }

    memcpy(p, target->addr, 6);
    put16(p + 6, 0xCC18);
    p[8] = target->psrm ? target->psrm : 0x01;
    p[9] = 0;
    put16(p + 10, (target->clock_offset & 0x8000) ? target->clock_offset : 0);
    p[12] = 1;

    {
        long age = acl_track_request_age(target->addr, now_ms());

        if (age >= 0 && age < ACL_REQ_PENDING_MS && !acl_track_handle(target->addr)) {
            pair_accept(hci, target->addr);
            inbound = 1;
        }
    }
    if (!inbound && !hci.ops->cmd(hci.ctx, BTA_OP_CREATE_CONNECTION, p, 13)) {
        return 0;
    }
    t0 = now_ms();
    deadline = t0 + T_PAIR_CONN_MS + T_PAIR_SETUP_MS;

    while (now_ms() < deadline) {
        int nEv, pr;
        long now = now_ms();

        pr = hci.ops->pump(hci.ctx, 40);
        if (pr < 0) {
            break;
        }

        while ((nEv = hci.ops->next_event(hci.ctx, ev, (int)sizeof ev)) > 0) {
            if (ev[0] == HCI_EV_COMMAND_STATUS && nEv >= 6) {
                unsigned rop = (unsigned)ev[4] | ((unsigned)ev[5] << 8);

                if (rop == HCI_OP_ACCEPT_CONNECTION_REQUEST && ev[2] != 0) {
                    if (inbound && !connected) goto done;
                } else if (rop == BTA_OP_CREATE_CONNECTION) {
                    if (ev[2] != HCI_STATUS_SUCCESS) goto done;
                } else if (rop == BTA_OP_AUTH_REQUESTED && ev[2] != 0) {
                    auth_sent = 0;
                    t_conn = now_ms();
                }
                continue;
            }

            if (ev[0] == HCI_EV_CONNECTION_REQUEST && nEv >= 12 &&
                ev[11] == HCI_LINK_TYPE_ACL && same_addr(ev + 2, target->addr) &&
                !connected && !inbound) {
                pair_accept(hci, target->addr);
                inbound = 1;
                continue;
            }

            if (ev[0] == HCI_EV_CONNECTION_COMPLETE && nEv >= 13 &&
                ev[11] == HCI_LINK_TYPE_ACL && same_addr(ev + 5, target->addr)) {
                if (ev[2] != 0) {
                    long age = acl_track_request_age(target->addr, now_ms());

                    if (ev[2] == HCI_STATUS_ACL_CONNECTION_EXISTS && inbound) continue;
                    if (ev[2] == HCI_STATUS_ACL_CONNECTION_EXISTS && age >= 0 &&
                        age < ACL_REQ_PENDING_MS) {
                        pair_accept(hci, target->addr);
                        inbound = 1;
                        t0 = now_ms();
                        continue;
                    }
                    goto done;
                }
                handle = (int)(le16(ev + 3) & 0x0FFF);
                connected = 1;
                t_conn = now_ms();
                continue;
            }

            if (ev[0] == HCI_EV_DISCONNECTION_COMPLETE && nEv >= 6 && connected &&
                ev[2] == HCI_STATUS_SUCCESS &&
                (int)(le16(ev + 3) & 0x0FFF) == handle) {
                connected = 0;
                goto done;
            }

            if (ev[0] == HCI_EV_AUTHENTICATION_COMPLETE && nEv >= 5 && connected &&
                (int)(le16(ev + 3) & 0x0FFF) == handle) {
                if (ev[2] == HCI_STATUS_SUCCESS) {
                    auth_ok = 1;
                } else {
                    if (io_replied && !io_resp) out->need_pair_mode = 1;
                    goto done;
                }
                continue;
            }

            if (ev[0] == HCI_EV_ENCRYPTION_CHANGE && nEv >= 6 && connected &&
                (int)(le16(ev + 3) & 0x0FFF) == handle) {
                if (ev[2] == HCI_STATUS_SUCCESS && ev[5]) {
                    enc_on = 1;
                    auth_ok = 1;
                }
                continue;
            }

            if (ev[0] == HCI_EV_PIN_CODE_REQUEST && nEv >= 8 &&
                same_addr(ev + 2, target->addr)) {
                unsigned char pin[23] = { 0 };
                int q;

                for (q = 0; q < 6; q++) pin[q] = ev[2 + q];
                pin[6] = 4;
                pin[7] = pin[8] = pin[9] = pin[10] = '0';
                fire_cmd(hci, BTA_OP_PIN_CODE_REPLY, pin, (int)sizeof pin);
                continue;
            }

            if (ev[0] == HCI_EV_LINK_KEY_REQUEST && nEv >= 8 &&
                same_addr(ev + 2, target->addr)) {
                fire_cmd(hci, BTA_OP_LINK_KEY_NEG_REPLY, ev + 2, 6);
                continue;
            }

            if (ev[0] == HCI_EV_LINK_KEY_NOTIFICATION && nEv >= 25 &&
                same_addr(ev + 2, target->addr)) {
                memcpy(link_key, ev + 8, 16);
                key_type = ev[24];
                key_ok = 1;
                continue;
            }

            if (ev[0] == HCI_EV_IO_CAPABILITY_REQUEST && nEv >= 8 &&
                same_addr(ev + 2, target->addr)) {
                static const unsigned char iocap[3] = { 0x03, 0x00, 0x04 };
                unsigned char rep[9];
                int q;

                for (q = 0; q < 6; q++) rep[q] = ev[2 + q];
                for (q = 0; q < 3; q++) rep[6 + q] = iocap[q];
                fire_cmd(hci, BTA_OP_IO_CAP_REPLY, rep, (int)sizeof rep);
                io_replied = 1;
                continue;
            }

            if (ev[0] == HCI_EV_IO_CAPABILITY_RESPONSE && nEv >= 11 &&
                same_addr(ev + 2, target->addr)) {
                io_resp = 1;
                continue;
            }

            if (ev[0] == HCI_EV_USER_CONFIRMATION_REQUEST && nEv >= 8 &&
                same_addr(ev + 2, target->addr)) {
                fire_cmd(hci, BTA_OP_USER_CONFIRM_REPLY, ev + 2, 6);
                continue;
            }
        }

        if (!(a2dp_pair_keep_acl && connected)) drain_acl(hci);

        if (connected && !auth_ok && !auth_sent) {
            put16(p, (unsigned)handle);
            fire_cmd(hci, BTA_OP_AUTH_REQUESTED, p, 2);
            auth_sent = 1;
        }
        if (connected && auth_ok && !enc_on && !enc_sent) {
            put16(p, (unsigned)handle);
            p[2] = 1;
            fire_cmd(hci, BTA_OP_SET_ENCRYPTION, p, 3);
            enc_sent = 1;
        }

        if (connected && enc_on && key_ok) {
            rc = 1;
            break;
        }

        if (!connected && now - t0 > T_PAIR_CONN_MS) {
            break;
        }
        if (connected && now - t_conn > T_PAIR_SETUP_MS) {
            if (io_replied && !io_resp) {
                out->need_pair_mode = 1;
            }
            break;
        }
    }

done:
    if (rc) {
        memcpy(out->link_key, link_key, 16);
        out->key_type = key_type;
        out->paired = 1;
        out->encrypted = 1;
        save_headset_ini(out);
    }

    if (rc && connected && enc_on && handle >= 0 && a2dp_pair_keep_acl) {
        out->handle = handle;
        return rc;
    }
    if (connected && handle >= 0) {
        int disconnected = 0;
        long w = now_ms() + 1500;

        put16(p, (unsigned)handle);
        p[2] = 0x13;
        fire_cmd(hci, BTA_OP_DISCONNECT, p, 3);
        while (now_ms() < w && !disconnected) {
            int nEv;

            if (hci.ops->pump(hci.ctx, 40) < 0) break;
            while ((nEv = hci.ops->next_event(hci.ctx, ev, (int)sizeof ev)) > 0) {
                if (ev[0] == HCI_EV_DISCONNECTION_COMPLETE && nEv >= 6 &&
                    ev[2] == HCI_STATUS_SUCCESS &&
                    (int)(le16(ev + 3) & 0x0FFF) == handle) {
                    disconnected = 1;
                    break;
                }
            }
            drain_acl(hci);
        }
    }
    return rc;
}

int a2dp_pair(a2dp_session *s, const a2dp_inq_dev *target, a2dp_pair_result *out)
{
    int r;

    if (!s) return 0;
    if (target && bta_block_has(target->addr)) {
        return 0;
    }
    hci_scan_pause_page(s->hci, "pairing");
    r = pair_paged(s, target, out);
    hci_scan_resume(s->hci);
    return r;
}

int a2dp_inquiry(a2dp_session *s, a2dp_inq_dev *out, int max, int *nfound)
{
    int r;

    if (!s) return 0;
    if (a2dp_scan_deadline_ms && hci_is_mediatek() && (s_inq_turn++ & 1))
        hci_scan_pause_page(s->hci, "scan");
    else
        hci_scan_pause(s->hci, "scan");
    r = inquiry_scan_off(s, out, max, nfound);
    hci_scan_resume(s->hci);
    return r;
}
