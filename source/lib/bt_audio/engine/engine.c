/* Bluetooth audio for AniketosHEN.
 * Ported from HearBridge-PS5 (https://github.com/X-F1REBALL-X/HearBridge-PS5),
 * Copyright (C) 2026 X-F1REBALL-X, licensed under GPL-3.0-or-later. */

#include "engine.h"
#include "volume.h"
#include "a2dp/a2dp.h"
#include "a2dp/avdtp.h"
#include "a2dp/btlink.h"
#include "a2dp/headset_ini.h"
#include "a2dp/paired.h"
#include "a2dp/devclass.h"
#include "a2dp/rate.h"
#include "a2dp/sbc.h"
#include "a2dp/sdp_a2dp.h"
#include "avcap2.h"
#include "diag.h"
#include "sysinfo.h"
#include "hci_cmd.h"
#include "hci_usb.h"
#include "adapter_pref.h"
#include "adapter.h"
#include "host_bdaddr.h"
#include "blocklist.h"
#include "btchip.h"
#include "realtek_fw.h"
#include "acl_track.h"
#include "stop.h"
#include "util.h"
#include "ctl.h"
#include "gain.h"
#include "hsprefs.h"
#include "eq.h"
#include "cswitch.h"
#include "rejoin.h"
#include "forgot.h"
#include "connreq.h"
#include "linkq.h"
#include "alerts.h"
#include "avrcp.h"
#include "night.h"
#include "linktune.h"
#include "rest_sys.h"
#include "utf8.h"

#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define STATE_DIR BTA_STATE_DIR
#define GAIN_PATH STATE_DIR "/gain"
#define KEYVOL_PATH STATE_DIR "/keyvol"
#define DIAG_PATH STATE_DIR "/diag.txt"
#define CHIP_PATH STATE_DIR "/chip"

#define PCM_CAP_FRAMES 1024

static int connect_abort(const unsigned char addr[6]);
static void note_event(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void set_why(const char *key);
static void ctl_set_state(const char *state, const char *device);
static int probe_link(btlink *link, headset_ini *ini, btlink **linkp, unsigned *psm);
static int set_target(const unsigned char *addr);

static int s_user_connect;
static int s_bg_paging;
static int s_bg_page_count;
static int s_has_kept_link;
static int s_has_target;
static unsigned char s_target_addr[6];
static btlink *s_ready_link;
static unsigned s_ready_link_psm;
static long s_avdtp_fail_ms;

static void idle_pump(hci_t hci, int ms)
{
    unsigned char ev[HCI_PKT_MAX];
    if (!hci.ops || hci.ops->pump(hci.ctx, ms) < 0) { usleep((useconds_t)ms * 1000); return; }
    while (hci.ops->next_event(hci.ctx, ev, (int)sizeof ev) > 0) { }
    while (hci.ops->next_acl(hci.ctx, ev, (int)sizeof ev) > 0) { }
}

static int transport_dead(hci_t hci)
{
    if (!hci.ops || bta_stop_requested()) return 0;
    return hci.ops->pump(hci.ctx, 0) < 0 && !bta_stop_requested();
}

static long wall_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    return (long)ts.tv_sec * 1000L + ts.tv_nsec / 1000000L;
}

static long s_clock_mono, s_clock_wall;
static int woke_up(void)
{
    long m = now_ms(), w = wall_ms();
    int gap = bta_resume_gap(s_clock_mono, m, s_clock_wall, w, BTA_WAKE_GAP_MS);
    s_clock_mono = m;
    s_clock_wall = w;
    return gap;
}

static int accept_one(btlink *link, const headset_ini *ini, int ms)
{
    unsigned char a[1][6], k[1][16], kt[1];
    int which = -1;
    memcpy(a[0], ini->addr, 6);
    memcpy(k[0], ini->link_key, 16);
    kt[0] = ini->key_type;
    return btlink_accept(link, (const unsigned char (*)[6])a,
                         (const unsigned char (*)[16])k, kt, 1, ms, &which) && which == 0;
}

#define BTA_PAGE_MS 5000
#define AUTO_OFF_FILE STATE_DIR "/no_auto_connect"
#define BTA_LW_MS 25000
#define BTA_LW_REARM_MS 60000
#define BTA_LW_SEEN_MS 8000
#define BTA_DROPPED_LISTEN_MS 10000
#define BTA_VOLQ_MS     15000
#define BTA_VOLQ_PAGE_MS 5000
#define BTA_BATT_WAIT_MS 8000

#define BTA_CALLBACK_MS 2500
static int probe_after(hci_t hci, btlink *link, headset_ini *ini, btlink **linkp, unsigned *psm);
static void turn_down_other_calls(hci_t hci, const unsigned char target[6]);

static int connect_and_probe(hci_t hci, headset_ini *ini, btlink **linkp,
                             unsigned *psm, int timeout_ms)
{
    btlink *link;

    *linkp = NULL;
    if (connect_abort(ini->addr)) return 0;
    if (!s_user_connect && s_avdtp_fail_ms && now_ms() - s_avdtp_fail_ms < 2500) {
        long wait_until = s_avdtp_fail_ms + 2500;
        while (now_ms() < wait_until) idle_pump(hci, 50);
    }
    link = btlink_create(hci, 1021, 7);
    if (!link) return 0;
    turn_down_other_calls(hci, ini->addr);
    (void)btlink_drop_stale(link, ini->addr);
    (void)btlink_pump(link, 50);
    {
        unsigned handle = acl_track_handle(ini->addr);
        long age = acl_track_request_age(ini->addr, now_ms());
        if (handle) {
            (void)btlink_drop_handle(link, handle, 2500);
        } else if (age >= 0 && age < ACL_REQ_PENDING_MS) {
            if (accept_one(link, ini, 2000)) return probe_after(hci, link, ini, linkp, psm);
        }
    }
    if (!btlink_connect(link, ini->addr, 0x01, 0, ini->link_key, ini->key_type,
                        ini->name, (int)sizeof ini->name, timeout_ms)) {
        int connected = 0;
        if (btlink_last_connect_fail() == 0x04 && !connect_abort(ini->addr)) {
            connected = accept_one(link, ini, 2000);
        } else if (!connect_abort(ini->addr) &&
                   (btlink_last_connect_fail() == 0x0B || btlink_last_connect_fail() == 0)) {
            unsigned handle = acl_track_handle(ini->addr);
            if (handle) {
                (void)btlink_drop_handle(link, handle, 2500);
                connected = btlink_connect(link, ini->addr, 0x01, 0, ini->link_key, ini->key_type,
                                           ini->name, (int)sizeof ini->name, timeout_ms);
            } else {
                long age = acl_track_request_age(ini->addr, now_ms());
                if (age >= 0 && age < ACL_REQ_PENDING_MS) {
                    connected = accept_one(link, ini, 2000);
                } else {
                    long wait_until = now_ms() + 1500;
                    while (!(handle = acl_track_any_handle(ini->addr)) &&
                           now_ms() < wait_until && !connect_abort(ini->addr))
                        if (btlink_pump(link, 50) < 0) break;
                    if (handle) {
                        (void)btlink_drop_handle(link, handle, 2500);
                        connected = btlink_connect(link, ini->addr, 0x01, 0, ini->link_key, ini->key_type,
                                                   ini->name, (int)sizeof ini->name, timeout_ms);
                    }
                }
            }
        }
        if (!connected) {
            btlink_destroy(link);
            return 0;
        }
    }
    return probe_after(hci, link, ini, linkp, psm);
}

static int probe_after(hci_t hci, btlink *link, headset_ini *ini, btlink **linkp, unsigned *psm)
{
    int probe_result = probe_link(link, ini, linkp, psm);
    if (probe_result == -2 && ini->ok && !connect_abort(ini->addr)) {
        btlink *callback_link;
        if (s_user_connect)
            note_event("%s hung up, waiting for it to call back", ini->name[0] ? ini->name : "The headset");
        callback_link = btlink_create(hci, 1021, 7);
        if (!callback_link) return probe_result;
        if (!accept_one(callback_link, ini, BTA_CALLBACK_MS)) {
            btlink_destroy(callback_link);
            return probe_result;
        }
        probe_result = probe_link(callback_link, ini, linkp, psm);
    }
    return probe_result;
}

static int probe_link(btlink *link, headset_ini *ini, btlink **linkp, unsigned *psm)
{
    int sdp_result;
    long wait_until = now_ms() + (btlink_is_incoming(link) ? 1500 : 150);
    while (now_ms() < wait_until) {
        if (btlink_pump(link, 30) < 0) break;
        if (!btlink_is_up(link) || btlink_chan_find_inbound(link, BTLINK_PSM_AVDTP)) break;
    }
    if (!btlink_is_up(link)) {
        btlink_destroy(link);
        return -2;
    }
    note_event("Connected securely");
    if (ini->ok && (btlink_chan_find_inbound(link, BTLINK_PSM_AVDTP) ||
                    btlink_chan_find_inbound(link, BTLINK_PSM_SDP))) {
        *psm = BTLINK_PSM_AVDTP;
        *linkp = link;
        return 1;
    }
    sdp_result = sdp_probe_a2dp_sink(link, 6000, psm);
    if (sdp_result == 0) {
        btlink_disconnect(link);
        btlink_destroy(link);
        return -1;
    }
    *linkp = link;
    return 1;
}

#define DEVICES_JSON  STATE_DIR "/devices.json"
#define SELECT_TXT    STATE_DIR "/select.txt"
#define STATUS_TXT    STATE_DIR "/status.txt"
#define PAIRED_INI    STATE_DIR "/paired.ini"
#define SAVED_JSON    STATE_DIR "/saved.json"
#define SELECT_WAIT_S 86400

#define SCAN_WINDOW_S 12

static void write_status(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void write_status(const char *fmt, ...)
{
    char line[128];
    FILE *f;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);

    CTL_LOCK(&bta_shared);
    snprintf(bta_shared.detail, sizeof bta_shared.detail, "%s", line);
    {
        size_t i = 0;
        while (line[i] && line[i] != ' ' && i + 1 < sizeof bta_shared.state) {
            bta_shared.state[i] = line[i];
            i++;
        }
        bta_shared.state[i] = 0;
    }
    CTL_UNLOCK(&bta_shared);
    f = fopen(STATUS_TXT ".tmp", "w");
    if (!f) return;
    fputs(line, f);
    fputc('\n', f);
    fclose(f);
    rename(STATUS_TXT ".tmp", STATUS_TXT);
}

static void json_str(FILE *f, const char *s)
{
    fputc('"', f);
    for (; *s; s++) {
        unsigned char ch = (unsigned char)*s;
        if (ch == '"' || ch == '\\') fprintf(f, "\\%c", ch);
        else if (ch < 0x20) fprintf(f, "\\u%04x", ch);
        else fputc(ch, f);
    }
    fputc('"', f);
}

static void write_devices(const a2dp_inq_dev *found, const int *order, int count)
{
    FILE *file = fopen(DEVICES_JSON ".tmp", "w");
    int i, written = 0;
    if (!file) return;
    fprintf(file, "{\n  \"version\": 1,\n  \"scanned_ms\": %ld,\n  \"devices\": [", now_ms());
    for (i = 0; i < count; i++) {
        const a2dp_inq_dev *device = &found[order[i]];
        const char *kind;
        char address[18];
        (void)bta_block_auto(device->addr, device->cod, device->name);
        if (bta_block_has(device->addr)) continue;
        if (bta_dev_rank(device->cod, device->name) < 0) continue;
        hci_addr_str(device->addr, address);
        fprintf(file, "%s\n    {\"index\": %d, \"addr\": \"%s\", \"name\": ",
                written++ ? "," : "", i, address);
        json_str(file, device->name);
        kind = bta_dev_kind(device->cod, device->name);
        fprintf(file, ", \"cod\": \"%06x\", \"kind\": \"%s\", \"rssi\": ",
                (unsigned)device->cod, kind ? kind : "audio");
        if (device->have_rssi) fprintf(file, "%d}", device->rssi);
        else fprintf(file, "null}");
    }
    fprintf(file, "\n  ]\n}\n");
    fclose(file);
    rename(DEVICES_JSON ".tmp", DEVICES_JSON);
}

static a2dp_inq_dev s_seen_devices[A2DP_INQ_MAX];
static int s_seen_count;

static void seen_clear(void)
{
    s_seen_count = 0;
    a2dp_rank_log_reset();
}

static void seen_merge(const a2dp_inq_dev *devs, int count)
{
    int i, j;
    for (i = 0; i < count; i++) {
        for (j = 0; j < s_seen_count; j++)
            if (!memcmp(s_seen_devices[j].addr, devs[i].addr, 6)) break;
        if (j == s_seen_count) {
            if (s_seen_count >= A2DP_INQ_MAX) continue;
            s_seen_count++;
            s_seen_devices[j] = devs[i];
        } else {
            char previous_name[A2DP_NAME_MAX];
            memcpy(previous_name, s_seen_devices[j].name, sizeof previous_name);
            s_seen_devices[j] = devs[i];
            if (!s_seen_devices[j].name[0])
                memcpy(s_seen_devices[j].name, previous_name, sizeof previous_name);
        }
    }
}

static int seen_publish(const a2dp_inq_dev *devs, int n, a2dp_inq_dev *found,
                        int *order, int *nfound)
{
    int ncand;
    seen_merge(devs, n);
    memcpy(found, s_seen_devices, sizeof s_seen_devices);
    *nfound = s_seen_count;
    ncand = a2dp_rank_sinks(found, *nfound, NULL, order, A2DP_INQ_MAX);
    write_devices(found, order, ncand);
    return ncand;
}

static void inquiry_progress(const a2dp_inq_dev *devs, int count)
{
    a2dp_inq_dev found[A2DP_INQ_MAX];
    int order[A2DP_INQ_MAX], found_count;
    (void)seen_publish(devs, count, found, order, &found_count);
}

enum { CMD_NONE, CMD_ADDR, CMD_INDEX, CMD_SCAN, CMD_RECONNECT, CMD_FORGET_CUR };
typedef struct { int kind, index, user; unsigned char addr[6]; } bta_cmd;

static headset_ini s_paired_devices[PAIRED_MAX];
static int s_paired_count;
static bta_cmd s_pending_cmd;
static bta_cswitch s_codec_switch;

static void publish_saved(const headset_ini *cur)
{
    char js[4096];
    int n = paired_json(s_paired_devices, s_paired_count, cur && cur->ok ? cur->addr : NULL, js, sizeof js);
    FILE *f;
    if (n < 0 || !(f = fopen(SAVED_JSON ".tmp", "w"))) return;
    fwrite(js, 1, (size_t)n, f);
    fclose(f);
    rename(SAVED_JSON ".tmp", SAVED_JSON);
}

#define WANT_HOLD_S 120
static unsigned char s_want_addr[6];
static long s_want_until;

static void want_device(const unsigned char addr[6])
{
    memcpy(s_want_addr, addr, 6);
    s_want_until = now_ms() + WANT_HOLD_S * 1000L;
}

static int want_blocks(const unsigned char addr[6])
{
    return s_want_until && now_ms() < s_want_until && memcmp(s_want_addr, addr, 6) != 0;
}

static unsigned char s_held_addrs[PAIRED_MAX][6];
static unsigned char s_hold_manual[PAIRED_MAX];
static int s_hold_count;

static long s_hold_ms;
static int hold_idx(const unsigned char a[6])
{
    int i;
    for (i = 0; i < s_hold_count; i++) if (!memcmp(s_held_addrs[i], a, 6)) return i;
    return -1;
}
static int held(const unsigned char a[6])
{
    return hold_idx(a) >= 0;
}

static int held_now(const unsigned char a[6], long now)
{
    int i = hold_idx(a);
    return i >= 0 && (s_hold_manual[i] || now - s_hold_ms < 30000);
}

static void hold_add(const unsigned char a[6], int manual)
{
    int i = hold_idx(a);
    s_hold_ms = now_ms();
    if (i >= 0) { if (manual) s_hold_manual[i] = 1; return; }
    if (s_hold_count >= PAIRED_MAX) return;
    s_hold_manual[s_hold_count] = (unsigned char)(manual != 0);
    memcpy(s_held_addrs[s_hold_count++], a, 6);
}

static bta_dropped s_dropped;
static struct { unsigned char addr[6]; long t; int on; } s_drop_accept;

static void accept_drop(hci_t hci, const unsigned char a[6])
{
    btlink_accept_request(hci, a, 1);
    memcpy(s_drop_accept.addr, a, 6);
    s_drop_accept.t = now_ms();
    s_drop_accept.on = 1;
}

static void hold_clear(const unsigned char a[6])
{
    int i;
    for (i = 0; i < s_hold_count; i++)
        if (!memcmp(s_held_addrs[i], a, 6)) {
            memmove(s_held_addrs[i], s_held_addrs[i + 1], (size_t)(s_hold_count - i - 1) * 6);
            memmove(s_hold_manual + i, s_hold_manual + i + 1, (size_t)(s_hold_count - i - 1));
            s_hold_count--;
            return;
        }
}

static void keep_identity(headset_ini *d)
{
    int i, s = paired_find(s_paired_devices, s_paired_count, d->addr);
    int blank = !d->name[0] || !strcmp(d->name, "-");
    if (s >= 0) {
        if (blank && s_paired_devices[s].name[0] && strcmp(s_paired_devices[s].name, "-")) {
            snprintf(d->name, sizeof d->name, "%s", s_paired_devices[s].name); blank = 0;
        }
        if (!d->cod) d->cod = s_paired_devices[s].cod;
    }
    for (i = 0; i < s_seen_count; i++)
        if (!memcmp(s_seen_devices[i].addr, d->addr, 6)) {
            if (blank && s_seen_devices[i].name[0]) {
                snprintf(d->name, sizeof d->name, "%s", s_seen_devices[i].name);
                blank = 0;
            }
            if (!d->cod) d->cod = s_seen_devices[i].cod;
        }
}

static void remember_device(const headset_ini *din)
{
    headset_ini dd = *din, *d = &dd;
    if (!d->ok) return;
    bta_forgot_clear(d->addr);
    keep_identity(d);
    paired_put(s_paired_devices, &s_paired_count, PAIRED_MAX, d);
    (void)paired_save(PAIRED_INI, s_paired_devices, s_paired_count);
    publish_saved(d);
}

static int use_saved(int i, headset_ini *ini)
{
    if (i < 0 || i >= s_paired_count) return 0;
    *ini = s_paired_devices[i];
    ini->ok = ini->have_addr = 1;
    keep_identity(ini);
            (void)headset_ini_save(ini);
    publish_saved(ini);
    return 1;
}

static unsigned s_cmd_seq_seen;

static int cmd_waiting(void)
{
    unsigned seq;
    CTL_LOCK(&bta_shared);
    seq = bta_shared.cmd_seq;
    CTL_UNLOCK(&bta_shared);
    return seq != s_cmd_seq_seen;
}

static int other_saved_calling(const unsigned char addr[6])
{
    int i;
    long now = now_ms();
    for (i = 0; i < s_paired_count; i++) {
        const unsigned char *a = s_paired_devices[i].addr;
        long age;
        if (!memcmp(a, addr, 6)) continue;
        if (held_now(a, now)) continue;
        age = acl_track_request_age(a, now);
        if (age >= 0 && age < ACL_REQ_PENDING_MS && !acl_track_handle(a)) return 1;
    }
    return 0;
}

static int s_rejoining;
static unsigned char s_rejoin_target[6];
static long s_listen_until;
static long s_listen_last_end;
static int  s_listen_used;
static int connect_abort(const unsigned char addr[6])
{
    FILE *file;
    char line[64];
    unsigned char parsed_addr[6];
    int should_stop = 1;
    int reset_requested, disconnect_requested;

    if (bta_stop_requested()) return 1;
    CTL_LOCK(&bta_shared);
    reset_requested = bta_shared.req_reset;
    disconnect_requested = bta_shared.req_disconnect;
    if (bta_shared.req_adapter) {
        CTL_UNLOCK(&bta_shared);
        return 1;
    }
    CTL_UNLOCK(&bta_shared);
    if (reset_requested || disconnect_requested) return 1;
    if (!s_user_connect && (s_bg_paging || (s_rejoining && !memcmp(addr, s_rejoin_target, 6)))) {
        int paused;
        CTL_LOCK(&bta_shared);
        paused = bta_shared.paused || bta_shared.req_disconnect;
        CTL_UNLOCK(&bta_shared);
        if (paused) return 1;
    }
    if (s_bg_paging && other_saved_calling(addr)) return 1;
    if (!cmd_waiting()) return 0;
    if (!s_user_connect) return 1;
    file = fopen(SELECT_TXT, "r");
    if (!file) return 0;
    if (fgets(line, sizeof line, file)) {
        line[strcspn(line, "\r\n")] = 0;
        if (!strncmp(line, "forget ", 7))
            should_stop = headset_parse_addr(line + 7, parsed_addr) &&
                          !memcmp(parsed_addr, addr, 6);
        else if (!strcmp(line, "reconnect"))
            should_stop = 1;
        else if (!strcmp(line, "scan"))
            should_stop = 0;
        else if (!strcmp(line, "scanu"))
            should_stop = 1;
        else if (headset_parse_addr(line, parsed_addr))
            should_stop = 1;
    }
    fclose(file);
    return should_stop;
}

static int press_is_for(const unsigned char addr[6])
{
    FILE *file;
    char line[64];
    unsigned char parsed_addr[6];
    int matches = 0;
    if (!cmd_waiting()) return 0;
    file = fopen(SELECT_TXT, "r");
    if (!file) return 0;
    if (fgets(line, sizeof line, file)) {
        line[strcspn(line, "\r\n")] = 0;
        if (!strcmp(line, "reconnect"))
            matches = paired_find(s_paired_devices, s_paired_count, addr) >= 0;
        else if (strncmp(line, "forget ", 7) && headset_parse_addr(line, parsed_addr))
            matches = !memcmp(parsed_addr, addr, 6);
    }
    fclose(file);
    return matches;
}

static void on_acl_up(const unsigned char addr[6])
{
    int index = paired_find(s_paired_devices, s_paired_count, addr);
    const char *stored_name = index >= 0 ? s_paired_devices[index].name : NULL;
    const char *display_name = stored_name && stored_name[0] ? stored_name : "-";
    note_event("Connecting to %s", stored_name && stored_name[0] ? stored_name : "the headset");
    write_status("connecting %s", display_name);
    ctl_set_state("connecting", stored_name);
}

static int s_streaming;

static volatile int s_rest_stop, s_rest_resume, s_rest_wake;
static void prefs_forget(const unsigned char addr[6]);

static void forget_device(const unsigned char addr[6], headset_ini *ini, int current)
{
    if (paired_drop(s_paired_devices, &s_paired_count, addr))
        paired_save(PAIRED_INI, s_paired_devices, s_paired_count);
    hold_clear(addr);
    if (!memcmp(s_want_addr, addr, 6)) s_want_until = 0;
    prefs_forget(addr);
    bta_forgot_add(addr);
    acl_track_request_clear(addr);
    if (current || (ini->ok && !memcmp(ini->addr, addr, 6))) {
        unlink(HEADSET_INI_PATH);
        memset(ini, 0, sizeof *ini);
    }
    publish_saved(ini);
}

static int poll_cmd(bta_cmd *cmd, headset_ini *ini)
{
    FILE *file;
    char line[64];
    CTL_LOCK(&bta_shared);
    s_cmd_seq_seen = bta_shared.cmd_seq;
    CTL_UNLOCK(&bta_shared);
    file = fopen(SELECT_TXT, "r");
    memset(cmd, 0, sizeof *cmd);
    if (!file) return 0;
    if (!fgets(line, sizeof line, file)) line[0] = 0;
    fclose(file);
    unlink(SELECT_TXT);
    line[strcspn(line, "\r\n")] = 0;
    if (!strcmp(line, "scan")) {
        cmd->kind = CMD_SCAN;
    } else if (!strcmp(line, "scanu")) {
        cmd->kind = CMD_SCAN;
        cmd->user = 1;
    } else if (!strcmp(line, "reconnect")) {
        cmd->kind = CMD_RECONNECT;
    } else if (!strncmp(line, "forget ", 7) && headset_parse_addr(line + 7, cmd->addr)) {
        int current = ini->ok && !memcmp(ini->addr, cmd->addr, 6);
        int paired_index = paired_find(s_paired_devices, s_paired_count, cmd->addr);
        int shown = 0;
        if (paired_index >= 0 && s_paired_devices[paired_index].name[0]) {
            CTL_LOCK(&bta_shared);
            shown = !strcmp(bta_shared.device, s_paired_devices[paired_index].name);
            CTL_UNLOCK(&bta_shared);
        }
        if (bta_forget_action(current, s_streaming) == BTA_FORGET_AFTER_DISCONNECT) {
            cmd->kind = CMD_FORGET_CUR;
            return 1;
        }
        forget_device(cmd->addr, ini, current);
        if (current || shown) {
            cmd->kind = CMD_SCAN;
            ctl_set_state("scanning", NULL);
            CTL_LOCK(&bta_shared);
            bta_shared.device[0] = 0;
            CTL_UNLOCK(&bta_shared);
            write_status("scanning");
        }
        publish_saved(ini);
    } else if (headset_parse_addr(line, cmd->addr)) {
        cmd->kind = CMD_ADDR;
    } else if (line[0] >= '0' && line[0] <= '9') {
        cmd->kind = CMD_INDEX;
        cmd->index = atoi(line);
    }
    return cmd->kind != CMD_NONE;
}

static const char *conn_fail_label(int result)
{
    if (result == -1) return "not-a2dp-sink";
    if (btlink_last_connect_fail() == 0x04) return "page-timeout";
    if (btlink_last_connect_fail() == 0x0B) return "link-held-elsewhere";
    return "connect-failed";
}

static int try_device_session(a2dp_session *a2dp, hci_t hci, const a2dp_inq_dev *device,
                              headset_ini *ini, btlink **linkp, unsigned *psm);
static int try_device(a2dp_session *a2dp, hci_t hci, const a2dp_inq_dev *device,
                      headset_ini *ini, btlink **linkp, unsigned *psm)
{
    unsigned char previous_target[6];
    int had_target, result;
    memcpy(previous_target, s_target_addr, 6);
    had_target = set_target(device->addr);
    result = try_device_session(a2dp, hci, device, ini, linkp, psm);
    set_target(had_target ? previous_target : NULL);
    return result;
}

static int try_device_session(a2dp_session *a2dp, hci_t hci, const a2dp_inq_dev *device,
                              headset_ini *ini, btlink **linkp, unsigned *psm)
{
    a2dp_pair_result pair_result;

    write_status("pairing %s", device->name[0] ? device->name : "-");
    bta_notify("notify.bt_audio.pairing", device->name[0] ? device->name : "?");
    memset(&pair_result, 0, sizeof pair_result);
    *linkp = NULL;
    a2dp_pair_keep_acl = 1;
    {
        int paired = a2dp_pair(a2dp, device, &pair_result);
        a2dp_pair_keep_acl = 0;
        if (!paired || !headset_ini_load(ini)) {
            if (paired && pair_result.handle >= 0) {
                btlink *link = btlink_create(hci, 1021, 7);
                if (link) {
                    (void)btlink_drop_handle(link, (unsigned)pair_result.handle, 1500);
                    btlink_destroy(link);
                }
            }
            if (pair_result.need_pair_mode)
                note_event("%s didn't pair. Put it in pairing mode "
                           "(hold the pair button until it flashes fast) and try again.",
                           device->name[0] ? device->name : "The headset");
            write_status("error pair-failed");
            return 0;
        }
    }
    if (device->name[0] && (!ini->name[0] || !strcmp(ini->name, "-")))
        snprintf(ini->name, sizeof ini->name, "%s", device->name);
    if (!ini->cod) ini->cod = device->cod;
    keep_identity(ini);
    (void)headset_ini_save(ini);
    remember_device(ini);
    if (pair_result.handle >= 0) {
        btlink *kept_link = btlink_create(hci, 1021, 7);
        int sdp = 0;
        if (kept_link && btlink_adopt(kept_link, (unsigned)pair_result.handle, ini->addr,
                                      ini->link_key, ini->key_type, ini->name)) {
            long settle_until = now_ms() + 300;
            while (now_ms() < settle_until)
                if (btlink_pump(kept_link, 30) < 0) break;
            if (btlink_chan_find_inbound(kept_link, BTLINK_PSM_AVDTP)) {
                *psm = BTLINK_PSM_AVDTP;
                sdp = 1;
            } else if (btlink_is_up(kept_link)) {
                btlink_set_cfg_timeout(kept_link, 3500);
                sdp_one_round = 1;
                sdp = sdp_probe_a2dp_sink(kept_link, 4000, psm);
                sdp_one_round = 0;
                btlink_set_cfg_timeout(kept_link, 0);
            } else {
                sdp = -2;
            }
            if (sdp == 0) {
                btlink_disconnect(kept_link);
                btlink_destroy(kept_link);
                write_status("error not-a2dp-sink");
                return 0;
            }
            if (sdp > 0) {
                *linkp = kept_link;
                s_has_kept_link = 1;
                write_status("connected %s", ini->name[0] ? ini->name : "-");
                return 1;
            }
        }
        if (kept_link && !btlink_is_up(kept_link) && !connect_abort(ini->addr)) {
            btlink_destroy(kept_link);
            kept_link = btlink_create(hci, 1021, 7);
            if (kept_link && accept_one(kept_link, ini, BTA_PAIR_CALLBACK_MS)) {
                int callback_probe = probe_link(kept_link, ini, linkp, psm);
                if (callback_probe == 1) {
                    write_status("connected %s", ini->name[0] ? ini->name : "-");
                    return 1;
                }
                if (callback_probe == -1) {
                    write_status("error not-a2dp-sink");
                    return 0;
                }
                if (callback_probe < 0) return 0;
            }
        }
        if (kept_link) {
            if (btlink_is_up(kept_link)) btlink_disconnect(kept_link);
            btlink_destroy(kept_link);
        }
        {
            long wait_until = now_ms() + 1000;
            while (now_ms() < wait_until) idle_pump(hci, 50);
        }
    }
    {
        int result = connect_and_probe(hci, ini, linkp, psm, 45000);
        if (result != 1) {
            write_status("error %s", conn_fail_label(result));
            return 0;
        }
    }
    remember_device(ini);
    write_status("connected %s", ini->name[0] ? ini->name : "-");
    return 1;
}

static int listen_saved(hci_t hci, headset_ini *ini, btlink **linkp, unsigned *psm, int ms)
{
    btlink *link;
    int probe_result;
    if (!ini || !ini->ok || ms <= 0) return 0;
    link = btlink_create(hci, 1021, 7);
    if (!link) return 0;
    if (!accept_one(link, ini, ms)) {
        btlink_destroy(link);
        return 0;
    }
    if (press_is_for(ini->addr)) {
        bta_cmd command;
        (void)poll_cmd(&command, ini);
    }
    probe_result = probe_link(link, ini, linkp, psm);
    return probe_result == 1;
}

static int listen_any_saved(hci_t hci, headset_ini *ini, btlink **linkp, unsigned *psm, int ms)
{
    unsigned char addresses[8][6], keys[8][16], key_types[8];
    int paired_indices[8];
    int candidate_count = 0, i, which = -1, probe_result;
    btlink *link;
    headset_ini candidate;

    for (i = 0; i < s_paired_count && candidate_count < 8; i++) {
        if (held_now(s_paired_devices[i].addr, now_ms())) continue;
        memcpy(addresses[candidate_count], s_paired_devices[i].addr, 6);
        memcpy(keys[candidate_count], s_paired_devices[i].link_key, 16);
        key_types[candidate_count] = s_paired_devices[i].key_type;
        paired_indices[candidate_count++] = i;
    }
    if (!candidate_count) {
        long end = now_ms() + ms;
        while (now_ms() < end && !bta_stop_requested() && !cmd_waiting())
            idle_pump(hci, 50);
        return 0;
    }
    link = btlink_create(hci, 1021, 7);
    if (!link) return 0;
    if (!btlink_accept(link, (const unsigned char (*)[6])addresses,
                       (const unsigned char (*)[16])keys, key_types,
                       candidate_count, ms, &which) ||
        which < 0 || which >= candidate_count) {
        btlink_destroy(link);
        return 0;
    }
    candidate = s_paired_devices[paired_indices[which]];
    candidate.ok = candidate.have_addr = 1;
    if (press_is_for(candidate.addr)) {
        bta_cmd command;
        (void)poll_cmd(&command, &candidate);
    }
    if (held(candidate.addr))
        hold_clear(candidate.addr);
    CTL_LOCK(&bta_shared);
    bta_shared.paused = 0;
    CTL_UNLOCK(&bta_shared);
    note_event("%s turned on, connecting", candidate.name[0] ? candidate.name : "Headset");
    probe_result = probe_link(link, &candidate, linkp, psm);
    if (probe_result != 1) return 0;
    *ini = candidate;
    keep_identity(ini);
    (void)headset_ini_save(ini);
    remember_device(ini);
    publish_saved(ini);
    return 1;
}

static int saved_peer(const unsigned char addr[6])
{
    return paired_find(s_paired_devices, s_paired_count, addr) >= 0 || bta_forgot_has(addr);
}

static void turn_down_other_calls(hci_t hci, const unsigned char target[6])
{
    int i;
    long now = now_ms();
    for (i = 0; i < s_paired_count + bta_forgot_count(); i++) {
        const unsigned char *addr = i < s_paired_count ?
            s_paired_devices[i].addr : bta_forgot_at(i - s_paired_count);
        long age;
        if (!addr || !memcmp(addr, target, 6)) continue;
        age = acl_track_request_age(addr, now);
        if (age >= 0 && age < ACL_REQ_PENDING_MS && !acl_track_handle(addr)) {
            if (i < s_paired_count && bta_dropped_recent(&s_dropped, addr, now, BTA_DROPPED_MS))
                accept_drop(hci, addr);
            else
                btlink_reject_request(hci, addr, i < s_paired_count ? 0x0D : 0x0F);
        }
    }
}

static unsigned char s_streaming_addr[6];
static volatile int s_switch_request;
static unsigned char s_switch_addr[6];

static int set_target(const unsigned char *a)
{
    int had = s_has_target;
    if (a) { memcpy(s_target_addr, a, 6); s_has_target = 1; }
    else s_has_target = 0;
    return had;
}

#define BTA_YIELD_MS 8000

static void conn_req_hook(hci_t hci, const unsigned char *event, int length)
{
    long now = now_ms();
    if (event && length >= 12) {
        const unsigned char *addr = event + 2;
        unsigned class_of_device = (unsigned)event[8] | ((unsigned)event[9] << 8) |
                                   ((unsigned)event[10] << 16);
        int paired_index = paired_find(s_paired_devices, s_paired_count, addr);
        int decision;
        bta_cr_in request;

        if (event[11] != 0x01) return;
        memset(&request, 0, sizeof request);
        (void)bta_block_auto(addr, class_of_device, NULL);
        request.blocked = bta_block_has(addr);
        request.is_av = bta_cod_is_av(class_of_device) ||
                        (paired_index >= 0 &&
                         !bta_block_is_controller(class_of_device,
                                                  s_paired_devices[paired_index].name));
        request.saved = paired_index >= 0;
        request.forgotten = bta_forgot_has(addr);
        request.is_target = s_has_target && !memcmp(addr, s_target_addr, 6);
        request.streaming_other = s_streaming && memcmp(addr, s_streaming_addr, 6) != 0;
        request.busy_other = (s_has_target && !request.is_target) ||
                             (s_streaming && !memcmp(addr, s_streaming_addr, 6));
        request.held = held(addr) && (s_streaming || held_now(addr, now));
        request.bg_page = s_bg_paging && s_has_target && !request.is_target && !s_streaming;
        request.just_dropped = request.saved &&
                               bta_dropped_recent(&s_dropped, addr, now, BTA_DROPPED_MS);
        decision = bta_connreq_decide(&request);
        switch (decision) {
        case BTA_CR_REJECT_UNKNOWN:
            btlink_reject_request(hci, addr, 0x0F);
            break;
        case BTA_CR_REJECT_BUSY:
            btlink_reject_request(hci, addr, 0x0D);
            break;
        case BTA_CR_ACCEPT_DROP:
            accept_drop(hci, addr);
            break;
        case BTA_CR_SWITCH:
            memcpy(s_switch_addr, addr, 6);
            s_switch_request = 1;
            break;
        case BTA_CR_LEAVE:
            hci_usb_yield(BTA_YIELD_MS);
            break;
        default:
            break;
        }
        return;
    }
    hci_usb_hint(s_streaming, s_has_target, s_rejoining || s_listen_until > 0);
    {
        static long last_check;
        int i;
        if (s_drop_accept.on) {
            unsigned handle = acl_track_handle(s_drop_accept.addr);
            if (s_has_target && !memcmp(s_target_addr, s_drop_accept.addr, 6)) {
                s_drop_accept.on = 0;
            } else if (handle) {
                btlink_hci_disconnect(hci, handle, 0x13);
                s_drop_accept.on = 0;
            } else if (now - s_drop_accept.t > 5000) {
                s_drop_accept.on = 0;
            }
        }
        if (now - last_check < 500) return;
        last_check = now;
        for (i = 0; i < s_paired_count + bta_forgot_count(); i++) {
            const unsigned char *addr = i < s_paired_count ?
                s_paired_devices[i].addr : bta_forgot_at(i - s_paired_count);
            long age;
            if (!addr) continue;
            if (s_has_target && !memcmp(addr, s_target_addr, 6)) continue;
            if (s_switch_request && !memcmp(addr, s_switch_addr, 6)) continue;
            age = acl_track_request_age(addr, now);
            if (age < 5000 || age >= ACL_REQ_PENDING_MS || acl_track_handle(addr)) continue;
            btlink_reject_request(hci, addr, i < s_paired_count ? 0x0D : 0x0F);
        }
    }
}

static int answer_saved_calls(hci_t hci, headset_ini *ini, btlink **linkp, unsigned *psm)
{
    int i, candidate_waiting = 0;
    long now = now_ms();
    for (i = 0; i < bta_forgot_count(); i++) {
        const unsigned char *forgotten = bta_forgot_at(i);
        long age = acl_track_request_age(forgotten, now);
        if (age >= 0 && age < ACL_REQ_PENDING_MS && !acl_track_handle(forgotten))
            btlink_reject_request(hci, forgotten, 0x0F);
    }
    for (i = 0; i < s_paired_count; i++) {
        long age = acl_track_request_age(s_paired_devices[i].addr, now);
        if (age < 0 || age >= ACL_REQ_PENDING_MS || acl_track_handle(s_paired_devices[i].addr))
            continue;
        if (bta_dropped_recent(&s_dropped, s_paired_devices[i].addr, now, BTA_DROPPED_MS)) {
            accept_drop(hci, s_paired_devices[i].addr);
            continue;
        }
        if (held_now(s_paired_devices[i].addr, now)) {
            btlink_reject_request(hci, s_paired_devices[i].addr, 0x0D);
            continue;
        }
        candidate_waiting = 1;
    }
    if (!candidate_waiting) return 0;
    return listen_any_saved(hci, ini, linkp, psm, 2500);
}

static int try_saved(hci_t hci, headset_ini *ini, btlink **linkp, unsigned *psm, int timeout_ms)
{
    int result, held_elsewhere;
    if (!ini->ok) return 0;
    if (s_user_connect) {
        note_event("Calling %s", ini->name[0] ? ini->name : "the headset");
        write_status("connecting %s", ini->name[0] ? ini->name : "-");
        ctl_set_state("connecting", ini->name);
    } else {
        write_status("disconnected waiting for %s", ini->name[0] ? ini->name : "-");
        ctl_set_state("disconnected", ini->name);
    }
    {
        unsigned char previous_target[6];
        int had_target;
        memcpy(previous_target, s_target_addr, 6);
        had_target = set_target(ini->addr);
        result = connect_and_probe(hci, ini, linkp, psm, timeout_ms);
        set_target(had_target ? previous_target : NULL);
    }
    if (result == 1) {
        remember_device(ini);
        if (press_is_for(ini->addr)) {
            bta_cmd command;
            (void)poll_cmd(&command, ini);
        }
        return 1;
    }
    if (s_user_connect && result != -1 && result != -2 &&
        bta_dropped_recent(&s_dropped, ini->addr, now_ms(), BTA_DROPPED_PAGE_MS)) {
        const char *name = ini->name[0] ? ini->name : "the headset";
        int listened;
        unsigned char previous_target[6];
        int had_target;
        memcpy(previous_target, s_target_addr, 6);
        had_target = set_target(ini->addr);
        listened = listen_saved(hci, ini, linkp, psm, BTA_DROPPED_LISTEN_MS);
        set_target(had_target ? previous_target : NULL);
        (void)woke_up();
        if (listened) {
            remember_device(ini);
            return 1;
        }
        if (cmd_waiting() || bta_stop_requested()) return 0;
        note_event("Turn %s off and on to reconnect", name);
        set_why("powercycle");
        return 0;
    }
    held_elsewhere = btlink_last_connect_fail() == 0x0B && !acl_track_handle(ini->addr) &&
                     !bta_dropped_recent(&s_dropped, ini->addr, now_ms(), BTA_DROPPED_PAGE_MS);
    if (s_user_connect) {
        const char *name = ini->name[0] ? ini->name : "headset";
        int connect_fail = btlink_last_connect_fail();
        if (result == -1) {
            note_event("%s is not an audio headset", name);
        } else if (result == -2) {
            note_event("%s hung up right after connecting", name);
        } else if (connect_fail == 0x04) {
            note_event("%s did not answer. Is it off, in its case or too far?", name);
        } else if (connect_fail == 0x0B && held_elsewhere) {
            note_event("%s is connected to the PS5 itself", name);
            note_event("Turn %s off and on, then press Connect", name);
        } else if (connect_fail == 0x0B) {
            note_event("%s is busy. Try again in a few seconds", name);
        } else {
            note_event("Could not connect to %s", name);
        }
    }
    if (btlink_last_connect_fail() == 0x04) {
        set_why("timeout");
    } else if (held_elsewhere) {
        set_why("powercycle");
        s_bg_page_count = BTA_AUTO_PAGES > BTA_RE_PAGES ? BTA_AUTO_PAGES : BTA_RE_PAGES;
    } else if (btlink_last_connect_fail() == 0x0B) {
        set_why("held");
    } else {
        set_why("failed");
    }
    return 0;
}

static int try_all_saved(hci_t hci, headset_ini *ini, btlink **linkp, unsigned *psm,
                         int first_ms, int rest_ms)
{
    int i, count = s_paired_count;
    headset_ini snapshot[PAIRED_MAX];
    memcpy(snapshot, s_paired_devices, sizeof snapshot);
    for (i = 0; i < count && !bta_stop_requested() && !cmd_waiting(); i++) {
        headset_ini candidate = snapshot[i];
        candidate.ok = candidate.have_addr = 1;
        if (held(candidate.addr)) {
            if (!s_user_connect) continue;
            hold_clear(candidate.addr);
        }
        if (want_blocks(candidate.addr)) continue;
        if (paired_find(s_paired_devices, s_paired_count, candidate.addr) < 0) continue;
        if (try_saved(hci, &candidate, linkp, psm, i ? rest_ms : first_ms)) {
            *ini = candidate;
            keep_identity(ini);
            (void)headset_ini_save(ini);
            publish_saved(ini);
            return 1;
        }
    }
    return 0;
}

static int try_pick(a2dp_session *a2dp, hci_t hci, const bta_cmd *cmd,
                    const a2dp_inq_dev *found, const int *order, int count,
                    headset_ini *ini, btlink **linkp, unsigned *psm)
{
    a2dp_inq_dev pick;
    int i;
    s_user_connect = 1;
    memset(&pick, 0, sizeof pick);
    if (bta_block_has(cmd->kind == CMD_INDEX && cmd->index >= 0 && cmd->index < count ?
                      found[order[cmd->index]].addr : cmd->addr)) {
        write_status("error %s -", conn_fail_label(0));
        return 0;
    }
    if (cmd->kind == CMD_INDEX) {
        if (cmd->index < 0 || cmd->index >= count) return 0;
        pick = found[order[cmd->index]];
        want_device(pick.addr);
        hold_clear(pick.addr);
    } else {
        int paired_index;
        want_device(cmd->addr);
        hold_clear(cmd->addr);
        bta_forgot_clear(cmd->addr);
        paired_index = paired_find(s_paired_devices, s_paired_count, cmd->addr);
        if (paired_index >= 0) {
            (void)use_saved(paired_index, ini);
            if (try_saved(hci, ini, linkp, psm, BTA_PAGE_MS)) return 1;
            write_status("error %s %s", conn_fail_label(0), ini->name[0] ? ini->name : "-");
            return 0;
        }
        for (i = 0; i < count; i++)
            if (!memcmp(found[order[i]].addr, cmd->addr, 6)) pick = found[order[i]];
        if (memcmp(pick.addr, cmd->addr, 6) || bta_dev_rank(pick.cod, pick.name) < 0) {
            write_status("error %s -", conn_fail_label(0));
            return 0;
        }
    }
    publish_saved(NULL);
    ctl_set_state("connecting", pick.name[0] ? pick.name : NULL);
    return try_device(a2dp, hci, &pick, ini, linkp, psm);
}

static int discover_and_select(a2dp_session *a2dp, hci_t hci, headset_ini *ini,
                               btlink **linkp, unsigned *psm, int scan_now)
{
    a2dp_inq_dev found[A2DP_INQ_MAX];
    int order[A2DP_INQ_MAX];
    int found_count = 0, candidate_count = 0;
    long timeout_at = now_ms() + SELECT_WAIT_S * 1000L, keep_error_at = -100000;
    long scan_until = 0;
    bta_cmd command;

    if (scan_now) {
        seen_clear();
        a2dp_scan_evmask_sent = 0;
        scan_until = now_ms() + SCAN_WINDOW_S * 1000L;
        a2dp_scan_deadline_ms = scan_until;
    } else {
        if (now_ms() - keep_error_at > 10000 && strncmp(bta_shared.detail, "error", 5)) {
            write_status("disconnected");
            ctl_set_state("disconnected", NULL);
        }
        if (s_seen_count) {
            found_count = s_seen_count;
            memcpy(found, s_seen_devices, sizeof s_seen_devices);
            candidate_count = a2dp_rank_sinks(found, found_count, NULL, order, A2DP_INQ_MAX);
        }
    }
    if (!ini->ok) bta_notify("notify.bt_audio.choose", NULL);
    while (now_ms() < timeout_at) {
        int wait_abort;
        if (bta_stop_requested()) return 0;
        if (transport_dead(hci)) return 0;
        CTL_LOCK(&bta_shared);
        wait_abort = bta_shared.req_disconnect;
        bta_shared.req_disconnect = 0;
        wait_abort = wait_abort || bta_shared.req_adapter || bta_shared.req_reset;
        CTL_UNLOCK(&bta_shared);
        if (wait_abort) return 0;
        if (now_ms() < scan_until && !cmd_waiting()) {
            a2dp_inq_dev inquiry_devices[A2DP_INQ_MAX];
            int inquiry_count = 0;
            if (now_ms() - keep_error_at > 10000) write_status("scanning");
            memset(inquiry_devices, 0, sizeof inquiry_devices);
            if (!a2dp_inquiry(a2dp, inquiry_devices, A2DP_INQ_MAX, &inquiry_count)) {
                if (bta_stop_requested()) return 0;
                write_status("error inquiry-failed");
                return 0;
            }
            candidate_count = seen_publish(inquiry_devices, inquiry_count, found, order,
                                           &found_count);
            if (!bta_scan_slots_left(scan_until, now_ms())) {
                scan_until = 0;
                a2dp_scan_deadline_ms = 0;
                if (now_ms() - keep_error_at > 10000)
                    write_status("waiting-selection %d", candidate_count);
            }
        }
        {
            int connect_requested;
            CTL_LOCK(&bta_shared);
            connect_requested = bta_shared.req_connect;
            bta_shared.req_connect = 0;
            if (connect_requested) bta_shared.paused = 0;
            CTL_UNLOCK(&bta_shared);
            if (connect_requested && !cmd_waiting()) {
                headset_ini candidate = *ini;
                if (!candidate.ok && s_paired_count) {
                    candidate = s_paired_devices[0];
                    candidate.ok = candidate.have_addr = 1;
                }
                if (candidate.ok) {
                    s_user_connect = 1;
                    hold_clear(candidate.addr);
                    if (try_saved(hci, &candidate, linkp, psm, BTA_PAGE_MS)) {
                        *ini = candidate;
                        keep_identity(ini);
                        (void)headset_ini_save(ini);
                        publish_saved(ini);
                        s_user_connect = 0;
                        return 1;
                    }
                    s_user_connect = 0;
                    write_status("error %s %s", conn_fail_label(0),
                                 candidate.name[0] ? candidate.name : "-");
                    keep_error_at = now_ms();
                }
            }
        }
        if (poll_cmd(&command, ini)) {
            int connected = 0;
            if (command.kind != CMD_SCAN) {
                scan_until = 0;
                a2dp_scan_deadline_ms = 0;
            }
            timeout_at = now_ms() + SELECT_WAIT_S * 1000L;
            if (command.kind == CMD_SCAN) {
                seen_clear();
                a2dp_scan_evmask_sent = 0;
                scan_until = now_ms() + SCAN_WINDOW_S * 1000L;
                a2dp_scan_deadline_ms = scan_until;
                continue;
            }
            s_user_connect = 1;
            if (command.kind == CMD_RECONNECT)
                connected = try_all_saved(hci, ini, linkp, psm, BTA_PAGE_MS, BTA_PAGE_MS);
            else
                connected = try_pick(a2dp, hci, &command, found, order, candidate_count,
                                     ini, linkp, psm);
            s_user_connect = 0;
            if (connected) return 1;
            if (command.kind != CMD_ADDR) write_status("waiting-selection %d", candidate_count);
            else keep_error_at = now_ms();
        }
        if (!cmd_waiting()) {
            idle_pump(hci, 100);
            if (answer_saved_calls(hci, ini, linkp, psm)) return 1;
        }
    }
    write_status("error selection-timeout");
    return 0;
}

static double sin_turns(double x)
{
    double t, t2;
    x -= (double)(long)x;
    if (x < 0) x += 1.0;

    if (x > 0.75) x -= 1.0;
    else if (x > 0.25) x = 0.5 - x;
    t = x * 6.283185307179586;
    t2 = t * t;
    return t * (1 - t2 / 6 * (1 - t2 / 20 * (1 - t2 / 42 * (1 - t2 / 72 *
           (1 - t2 / 110)))));
}

static void fill_sine_1k(int16_t *out, int frames, int sample_rate, double *phase)
{
    double step = 1000.0 / (double)sample_rate;
    int i;
    for (i = 0; i < frames; i++) {
        int16_t v = (int16_t)(sin_turns(*phase) * 16383.0);
        out[i * 2] = out[i * 2 + 1] = v;
        *phase += step;
        if (*phase >= 1.0) *phase -= 1.0;
    }
}

static void set_why(const char *key)
{
    CTL_LOCK(&bta_shared);
    snprintf(bta_shared.why, sizeof bta_shared.why, "%s", key ? key : "");
    CTL_UNLOCK(&bta_shared);
}

static void ctl_set_state(const char *state, const char *device)
{
    CTL_LOCK(&bta_shared);
    snprintf(bta_shared.state, sizeof bta_shared.state, "%s", state);
    if (!strcmp(state, "streaming")) bta_shared.why[0] = 0;
    if (device) snprintf(bta_shared.device, sizeof bta_shared.device, "%s", device);
    if (strcmp(state, "streaming")) ctl_clear_link(&bta_shared, !strcmp(state, "paused"));
    CTL_UNLOCK(&bta_shared);
}

static int read_gain_pct(void)
{
    FILE *f = fopen(GAIN_PATH, "r");
    char buf[32];
    int pct = -1;
    if (f) {
        if (fgets(buf, sizeof buf, f)) pct = gain_parse_pct(buf);
        fclose(f);
    }
    return pct < 0 ? BTA_GAIN_DEFAULT_PCT : pct;
}

static int read_key_vol(void)
{
    FILE *f = fopen(KEYVOL_PATH, "r");
    char buf[8] = "";
    if (f) { if (!fgets(buf, sizeof buf, f)) buf[0] = 0; fclose(f); }
    return buf[0] != '0';
}

static void write_key_vol(int on)
{
    FILE *f = fopen(KEYVOL_PATH ".tmp", "w");
    if (!f) return;
    fputs(on ? "1\n" : "0\n", f);
    fclose(f);
    rename(KEYVOL_PATH ".tmp", KEYVOL_PATH);
}

static void write_gain_pct(int pct)
{
    char buf[16];
    FILE *f = fopen(GAIN_PATH ".tmp", "w");
    if (!f) return;
    gain_format(pct, buf, sizeof buf);
    fputs(buf, f);
    fclose(f);
    rename(GAIN_PATH ".tmp", GAIN_PATH);
}

static bta_prefs s_headset_prefs;
static unsigned char s_prefs_addr[6];
static int s_has_prefs;

static void prefs_from_ctl(void)
{
    s_headset_prefs.codec = bta_shared.codec_pref;
    s_headset_prefs.latency_ms = bta_shared.latency_ms;
    s_headset_prefs.lat_auto = bta_shared.latency_auto != 0;
    s_headset_prefs.night = bta_shared.night;
    s_headset_prefs.eq_on = bta_shared.eq_on;
    memcpy(s_headset_prefs.eq_db, bta_shared.eq_db, sizeof s_headset_prefs.eq_db);
}

static void prefs_to_ctl(void)
{
    bta_shared.codec_pref = s_headset_prefs.codec;
    bta_shared.latency_ms = bta_latency_clamp(s_headset_prefs.latency_ms);
    bta_shared.latency_auto = bta_prefs_lat_auto(&s_headset_prefs);
    bta_shared.night = s_headset_prefs.night;
    bta_shared.eq_on = s_headset_prefs.eq_on;
    memcpy(bta_shared.eq_db, s_headset_prefs.eq_db, sizeof bta_shared.eq_db);
    bta_shared.eq_seq++;
    bta_shared.gain_pct = bta_prefs_gain(&s_headset_prefs);
}

static void prefs_forget(const unsigned char addr[6])
{
    char path[160];
    bta_prefs_path(BTA_PREFS_DIR, addr, path, (int)sizeof path);
    (void)unlink(path);
    if (s_has_prefs && !memcmp(addr, s_prefs_addr, 6)) s_has_prefs = 0;
}

static void prefs_save(void)
{
    if (!s_has_prefs) return;
    (void)bta_prefs_save(BTA_PREFS_DIR, s_prefs_addr, &s_headset_prefs);
}

static void persist_gain_if_dirty(void)
{
    int gain_percent = -1, save_prefs = 0, key_volume = -1;
    CTL_LOCK(&bta_shared);
    if (bta_shared.key_vol_dirty) {
        key_volume = bta_shared.key_vol;
        bta_shared.key_vol_dirty = 0;
    }
    if (bta_shared.gain_dirty) {
        gain_percent = bta_shared.gain_pct;
        bta_shared.gain_dirty = 0;
        if (s_has_prefs) {
            s_headset_prefs.gain_pct = gain_percent;
            s_headset_prefs.gain_user = 1;
            save_prefs = 1;
        }
    }
    if (bta_shared.prefs_dirty) {
        prefs_from_ctl();
        save_prefs = 1;
        bta_shared.prefs_dirty = 0;
    }
    CTL_UNLOCK(&bta_shared);
    if (save_prefs) prefs_save();
    if (key_volume >= 0) write_key_vol(key_volume);
    if (gain_percent >= 0) write_gain_pct(gain_percent);
}

static void prefs_attach(const unsigned char addr[6])
{
    bta_prefs loaded;
    bta_prefs_default(&loaded);
    if (s_has_prefs && !memcmp(addr, s_prefs_addr, 6)) return;
    persist_gain_if_dirty();
    memcpy(s_prefs_addr, addr, 6);
    s_has_prefs = 1;
    if (bta_prefs_load(BTA_PREFS_DIR, addr, &loaded)) {
        s_headset_prefs = loaded;
        CTL_LOCK(&bta_shared);
        prefs_to_ctl();
        bta_shared.prefs_dirty = 0;
        CTL_UNLOCK(&bta_shared);
    } else {
        s_headset_prefs = loaded;
        CTL_LOCK(&bta_shared);
        prefs_from_ctl();
        bta_prefs_new_headset(&s_headset_prefs);
        bta_shared.latency_ms = s_headset_prefs.latency_ms;
        bta_shared.latency_auto = s_headset_prefs.lat_auto = 1;
        bta_shared.gain_pct = bta_prefs_gain(&s_headset_prefs);
        CTL_UNLOCK(&bta_shared);
        prefs_save();
    }
}

static volatile int s_rest_quit;

static pthread_t s_rest_thread;
static int s_rest_thread_started;
static void *rest_thread(void *arg)
{
    bta_rest rest;
    long previous_mono = now_ms(), previous_wall = wall_ms();
    int watch;
    (void)arg;
    bta_rest_init(&rest);
    CTL_LOCK(&bta_shared);
    watch = bta_rest_sys_avail();
    bta_shared.rest_watch = watch;
    CTL_UNLOCK(&bta_shared);
    if (!watch) return NULL;
    while (!s_rest_quit && !bta_stop_requested()) {
        long mono_now = now_ms(), wall_now = wall_ms();
        int woke = bta_resume_gap(previous_mono, mono_now, previous_wall, wall_now,
                                  BTA_WAKE_GAP_MS);
        int action = bta_rest_step(&rest, bta_rest_sys_going_down(), woke, s_streaming,
                                   mono_now);
        previous_mono = mono_now;
        previous_wall = wall_now;
        if (action == BTA_REST_STOP) {
            s_rest_stop = 1;
        } else if (action == BTA_REST_RESUME) {
            s_rest_wake = 1;
        }
        usleep(250 * 1000);
    }
    return NULL;
}

static void note_event(const char *fmt, ...)
{
    char buf[BTA_EVENT_LEN];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    (void)bta_utf8_clean(buf);
    ctl_event(&bta_shared, buf);
}

static int codec_switch_in_place(avdtp_session *avdtp, btlink *link,
                                 int requested_codec, int disable_xq)
{
    bta_cs_begin(&s_codec_switch, requested_codec, disable_xq);
    while (s_codec_switch.step == BTA_CS_INPLACE || s_codec_switch.step == BTA_CS_INPLACE_SBC) {
        int codec = s_codec_switch.step == BTA_CS_INPLACE ?
            s_codec_switch.want : BTA_CODEC_SBC;
        int switched = avdtp_switch_codec(avdtp, codec, s_codec_switch.no_xq);
        int channel_open = btlink_is_up(link) && btlink_chan_is_open(link, avdtp->sig_scid);
        bta_cs_next(&s_codec_switch, switched, channel_open);
    }
    if (s_codec_switch.step == BTA_CS_DONE) {
        note_event("Sound quality changed");
        s_codec_switch.step = BTA_CS_IDLE;
        return 1;
    }
    return 0;
}

typedef struct {
    avdtp_session *avdtp;
    sbc_encoder *encoder;
    btlink *link;
    bta_rate rate;
    int frame_bytes, frame_samples, frames_per_packet, mtu;
    bta_tune tune;
    int queue_ms;
    long backlog_sum, backlog_count;
    int rate_hz;
    unsigned char buf[HCI_PKT_MAX];
    int nbytes, nframes;
    long packets, frames;
    unsigned long tune_sent, tune_credits;
    long tune_drops, tune_at;
} sbc_packer;

static int packer_fit(const sbc_packer *p)
{
    int frames = bta_frames_per_packet(p->mtu, p->frame_bytes);
    int latency_cap = bta_latency_frames_cap(p->queue_ms, p->rate_hz, p->frame_samples);
    int payload_cap = (int)sizeof p->buf - BTA_MEDIA_HDR;
    if (frames * p->frame_bytes > payload_cap)
        frames = payload_cap / p->frame_bytes;
    if (latency_cap > 0 && frames > latency_cap) frames = latency_cap;
    return frames < 1 ? 1 : frames;
}

static void packer_size(sbc_packer *p)
{
    p->frame_bytes = (int)sbc_encoder_frame_bytes(p->encoder);
    p->frames_per_packet = packer_fit(p);
    if (p->tune.max_pp > 0 && p->frames_per_packet > p->tune.max_pp)
        p->frames_per_packet = p->tune.max_pp;
    if (p->link && p->rate_hz > 0) {
        long packet_ms = (long)p->frames_per_packet * p->frame_samples * 1000L / p->rate_hz;
        btlink_set_media_pace(p->link, packet_ms);
        btlink_set_media_cap(p->link, bta_media_queue_cap((int)packet_ms, p->queue_ms));
    }
}

static void packer_flush(sbc_packer *p)
{
    int bitpool;
    if (p->nframes <= 0) return;
    if (avdtp_send_media(p->avdtp, p->buf, p->nbytes, p->frame_samples * p->nframes,
                         p->nframes)) {
        p->packets++;
        p->frames += p->nframes;
    }
    p->nbytes = p->nframes = 0;
    p->backlog_sum += btlink_tx_backlog(p->link);
    p->backlog_count++;
    bitpool = bta_rate_update(&p->rate, now_ms(), btlink_tx_backlog(p->link),
                              btlink_media_cap(p->link), btlink_tx_dropped(p->link));
    if (bitpool != sbc_encoder_bitpool(p->encoder)) {
        sbc_encoder_set_bitpool(p->encoder, bitpool);
        packer_size(p);
    }
}

static void tune_link(sbc_packer *p, long now)
{
    unsigned long sent = 0, credits = 0;
    long drops = btlink_tx_dropped(p->link), dt;
    int packet_ms, queue_cap, action;
    double need_pps, credit_pps;
    bta_tune_in tune_in;

    btlink_tx_counters(p->link, &sent, &credits, NULL);
    if (!p->tune_at || sent < p->tune_sent) {
        p->tune_sent = sent;
        p->tune_credits = credits;
        p->tune_drops = drops;
        p->tune_at = now;
        bta_tune_init(&p->tune);
        return;
    }
    dt = now - p->tune_at;
    if (dt < 900) return;
    packet_ms = p->rate_hz > 0 ?
        p->frames_per_packet * p->frame_samples * 1000 / p->rate_hz : 25;
    if (packet_ms < 1) packet_ms = 1;
    need_pps = 1000.0 / packet_ms;
    credit_pps = (double)(credits - p->tune_credits) * 1000.0 / (double)dt;

    queue_cap = bta_media_queue_cap(packet_ms, p->queue_ms);
    if (queue_cap != btlink_media_cap(p->link)) btlink_set_media_cap(p->link, queue_cap);

    memset(&tune_in, 0, sizeof tune_in);
    tune_in.now = now;
    tune_in.per_pkt = p->frames_per_packet;
    tune_in.fit_pp = packer_fit(p);
    tune_in.cred_pps = credit_pps;
    tune_in.need_pps = need_pps;
    tune_in.new_drops = drops > p->tune_drops ? (int)(drops - p->tune_drops) : 0;
    tune_in.backlog = btlink_tx_backlog(p->link);
    tune_in.cap = btlink_media_cap(p->link);
    action = bta_tune_step(&p->tune, &tune_in);
    if (action == BTA_TUNE_DIP) {
        int old_bitpool = sbc_encoder_bitpool(p->encoder);
        bta_rate_hold_floor(&p->rate, now, p->tune.freeze_until);
        if (p->rate.cur != old_bitpool) {
            sbc_encoder_set_bitpool(p->encoder, p->rate.cur);
            packer_size(p);
        }
    } else if (action != BTA_TUNE_KEEP) {
        packer_size(p);
    }
    if (credit_pps < need_pps * 1.15 && btlink_tx_backlog(p->link) > BTA_RATE_SLACK)
        bta_rate_not_calm(&p->rate, now);
    p->tune_sent = sent;
    p->tune_credits = credits;
    p->tune_drops = drops;
    p->tune_at = now;
}

static int packer_feed(sbc_packer *p, const int16_t *pcm, int frames)
{
    int offset = 0;
    while (offset < frames) {
        int chunk = frames - offset, written;
        if (chunk > p->frame_samples) chunk = p->frame_samples;
        written = sbc_encoder_encode(p->encoder, pcm + offset * 2, chunk,
                                     p->buf + p->nbytes,
                                     sizeof p->buf - (size_t)p->nbytes);
        offset += chunk;
        if (written < 0) return 0;
        if (written == 0) continue;
        if (p->nframes && BTA_MEDIA_HDR + p->nbytes + written > p->mtu) {
            unsigned char overflow[HCI_PKT_MAX];
            memcpy(overflow, p->buf + p->nbytes, (size_t)written);
            packer_flush(p);
            memcpy(p->buf, overflow, (size_t)written);
        }
        p->nbytes += written;
        p->nframes++;
        if (p->nframes >= p->frames_per_packet ||
            p->nbytes + p->frame_bytes > (int)sizeof p->buf)
            packer_flush(p);
    }
    return 1;
}

enum { RUN_DROPPED = 0, RUN_STOP = 1, RUN_FAIL = 2, RUN_PAUSED = 3, RUN_SWITCH = 4, RUN_AWAY = 5,
       RUN_FORGOT = 6, RUN_SWITCH_IN = 7 };

static int run_session(a2dp_session *a2dp, hci_t hci, headset_ini *ini)
{
    btlink *link = NULL;
    avdtp_session avdtp;
    sbc_encoder *encoder = NULL;
    avcap2_session *capture = NULL;
    sbc_config sbc_cfg;
    sbc_packer packer;
    unsigned avdtp_psm = 0, mtu;
    int16_t pcm[PCM_CAP_FRAMES * 2];
    int result = RUN_FAIL, connect_result = 0;
    long start_ms, stat_ms, samples = 0, reads_empty = 0;
    double sine_phase = 0.0;
    float peak_seen = 0.f;
    int tone = 0, gain_milli = 1000, out_peak = 0, gain_pct, muted;
    bta_night night;
    bta_batt_alert battery_alert;
    int rest_now = 0;
    int headset_volume = -1, avrcp_state = 0, want_codec = BTA_CODEC_AUTO;
    int xq_bad_seconds = 0, xq_low_seconds = 0, settle_seconds = 0;
    static bta_eq eq;
    unsigned eq_seq = 0;
    long xq_drops = 0;
    int latency_changed = 0;
    bta_latency latency;
    int switch_codec = -1, switch_no_xq = 0, switched = 0;
    int vol_applied = 0, vol_auto = 0;
    unsigned char forget_addr[6];
    unsigned char switch_from[6];
    bta_linkq link_quality;
    bta_lat_backoff latency_backoff;
    bta_lat_auto latency_auto;
    int auto_latency_on = 0;
    long auto_drops = 0;
    int auto_full_seconds = 0;
    int flood_seconds = 0, flood_stage = 0, flood_restarts = 0;
    int headset_dirty = 0, latency_samples = 0;
    long latency_sum = 0;

    memset(&avdtp, 0, sizeof avdtp);
    {
        bta_cmd pending = s_pending_cmd;
        int user_request = s_user_connect;
        memset(&s_pending_cmd, 0, sizeof s_pending_cmd);
        if (s_ready_link) {
            link = s_ready_link;
            avdtp_psm = s_ready_link_psm;
            s_ready_link = NULL;
            connect_result = 1;
        } else if (pending.kind == CMD_ADDR || pending.kind == CMD_INDEX) {
            a2dp_inq_dev found[A2DP_INQ_MAX];
            int order[A2DP_INQ_MAX];
            int count = 0;
            if (pending.kind == CMD_INDEX && s_seen_count) {
                memcpy(found, s_seen_devices, sizeof s_seen_devices);
                count = a2dp_rank_sinks(found, s_seen_count, NULL, order, A2DP_INQ_MAX);
            }
            connect_result = try_pick(a2dp, hci, &pending, found, order, count, ini, &link, &avdtp_psm);
        } else if (pending.kind == CMD_RECONNECT || (user_request && pending.kind == CMD_NONE)) {
            int reconnect_case = pending.kind == CMD_RECONNECT && s_codec_switch.step == BTA_CS_RECONNECT;
            if (ini->ok) {
                hold_clear(ini->addr);

                if (reconnect_case) {
                    int left = s_codec_switch.delay_ms > 0 ? (int)s_codec_switch.delay_ms : 8000;
                    while (left > 0 && connect_result != 1 && !bta_stop_requested() && !cmd_waiting()) {
                        int slice = left > 5000 ? 5000 : left;
                        connect_result = listen_saved(hci, ini, &link, &avdtp_psm, slice);
                        left -= slice;
                    }
                }
                if (connect_result != 1 && !bta_stop_requested() && !cmd_waiting() &&
                    !connect_abort(ini->addr))
                    connect_result = try_saved(hci, ini, &link, &avdtp_psm, BTA_PAGE_MS);
                while (reconnect_case && connect_result != 1 && !bta_stop_requested() && !cmd_waiting() &&
                       bta_cs_next(&s_codec_switch, 0, 0) == BTA_CS_RECONNECT) {
                    int left = s_codec_switch.delay_ms > 0 ? (int)s_codec_switch.delay_ms : 8000;
                    write_status("disconnected waiting for %s", ini->name[0] ? ini->name : "-");
                    while (left > 0 && !bta_stop_requested() && !cmd_waiting()) {
                        int slice = left > 5000 ? 5000 : left;
                        if (listen_saved(hci, ini, &link, &avdtp_psm, slice)) { connect_result = 1; break; }
                        left -= slice;
                    }
                    if (connect_result == 1) break;
                    if (bta_stop_requested() || cmd_waiting() || connect_abort(ini->addr)) break;
                    hold_clear(ini->addr);
                    connect_result = try_saved(hci, ini, &link, &avdtp_psm, BTA_PAGE_MS);
                }
                if (reconnect_case)
                note_event("%s", connect_result == 1 ?
                           "Headset reconnected" : "Could not reconnect. Press Connect");
                if (connect_result != 1)
                    write_status("error %s %s", conn_fail_label(0), ini->name[0] ? ini->name : "-");
            } else if (s_paired_count) {
                headset_ini first = s_paired_devices[0];
                first.ok = first.have_addr = 1;
                hold_clear(first.addr);
                connect_result = try_saved(hci, &first, &link, &avdtp_psm, BTA_PAGE_MS);
                if (connect_result == 1) {
                    *ini = first;
                    keep_identity(ini);
            (void)headset_ini_save(ini);
                    publish_saved(ini);
                } else {
                    write_status("error %s %s", conn_fail_label(0), first.name[0] ? first.name : "-");
                }
            }
        }
        s_user_connect = 0;
        s_codec_switch.step = BTA_CS_IDLE;
        if (bta_stop_requested()) { result = RUN_STOP; goto done; }
        if (connect_result != 1) {
            {
                int selected = discover_and_select(a2dp, hci, ini, &link, &avdtp_psm, pending.kind == CMD_SCAN);
                if (!selected) {
                    goto done;
                }
            }
        }
    }
    set_target(ini->addr);

    prefs_attach(ini->addr);
    CTL_LOCK(&bta_shared);
    want_codec = bta_shared.codec_pref;
    CTL_UNLOCK(&bta_shared);
    {
        int avdtp_ready;
        avdtp.held_codec = s_headset_prefs.held_codec;
        avdtp.held_bp = s_headset_prefs.held_bp;
        avdtp_ready = avdtp_setup(&avdtp, link, avdtp_psm, want_codec, s_headset_prefs.auto_no_xq);
        if (!avdtp_ready && avdtp.unsupported_format) {
            s_has_kept_link = 0;
            write_status("error unsupported-format %s", ini->name[0] ? ini->name : "-");
            bta_notify("notify.bt_audio.unsupported", ini->name[0] ? ini->name : "?");
            goto done;
        }
        if (!avdtp_ready && s_has_kept_link && !bta_stop_requested()) {
            btlink_disconnect(link);
            btlink_destroy(link);
            link = NULL;
            memset(&avdtp, 0, sizeof avdtp);
            avdtp.held_codec = s_headset_prefs.held_codec;
            avdtp.held_bp = s_headset_prefs.held_bp;
            {
                long w = now_ms() + 1000;
                while (now_ms() < w) idle_pump(hci, 50);
            }
            s_user_connect = 1;
            s_avdtp_fail_ms = now_ms();
            avdtp_ready = connect_and_probe(hci, ini, &link, &avdtp_psm, BTA_PAGE_MS) == 1 &&
                    avdtp_setup(&avdtp, link, avdtp_psm, want_codec, s_headset_prefs.auto_no_xq);
            s_user_connect = 0;
        }
        s_has_kept_link = 0;
        if (!avdtp_ready) {
            s_avdtp_fail_ms = now_ms();
            write_status("error avdtp");
            goto done;
        }
    }

stream_setup:
    if (want_codec != BTA_CODEC_AUTO && avdtp.codec.codec != want_codec) {
        want_codec = avdtp.codec.codec;
        CTL_LOCK(&bta_shared);
        bta_shared.codec_pref = want_codec;
        bta_shared.prefs_dirty = 1;
        CTL_UNLOCK(&bta_shared);
    }
    memset(&sbc_cfg, 0, sizeof sbc_cfg);
    sbc_cfg.sample_rate = avdtp.sink.sample_rate ? avdtp.sink.sample_rate : 48000;
    sbc_cfg.channels = avdtp.sink.channels ? avdtp.sink.channels : 2;
    if (sbc_cfg.sample_rate != 48000 || sbc_cfg.channels != 2) {
        write_status("error unsupported-format %s", ini->name[0] ? ini->name : "-");
        goto done;
    }
    sbc_cfg.bitpool = avdtp.bitpool;
    sbc_cfg.blocks = 16;
    sbc_cfg.subbands = 8;
    sbc_cfg.allocation = 0;
    sbc_cfg.joint_stereo = avdtp.sink.joint_stereo;
    memcpy(sbc_cfg.a2dp_ie, avdtp.sbc_cfg, 4);
    sbc_cfg.have_a2dp_ie = 1;
    encoder = sbc_encoder_open(&sbc_cfg);
    if (!encoder) {
        goto done;
    }

    if (!capture) capture = avcap2_session_open();
    if (!capture) {
        goto done;
    }

    memset(&packer, 0, sizeof packer);
    bta_tune_init(&packer.tune);
    packer.avdtp = &avdtp;
    packer.encoder = encoder;
    packer.link = link;
    packer.frame_samples = sbc_encoder_frame_samples(encoder);
    mtu = btlink_chan_peer_mtu(link, avdtp.media_scid);
    if (!mtu) mtu = 672;
    packer.mtu = (int)mtu;
    packer.rate_hz = sbc_cfg.sample_rate;
    bta_linkq_init(&link_quality);
    bta_lat_backoff_init(&latency_backoff);
    bta_lat_auto_init(&latency_auto, s_has_prefs ? s_headset_prefs.lat_learned : 0);
    auto_drops = btlink_tx_dropped(link);
    CTL_LOCK(&bta_shared);
    auto_latency_on = bta_shared.latency_auto;
    packer.queue_ms = auto_latency_on ? latency_auto.cur_ms : bta_latency_clamp(bta_shared.latency_ms);
    bta_shared.lat_auto_ms = auto_latency_on ? latency_auto.cur_ms : 0;
    bta_shared.lat_backoff_ms = 0;
    CTL_UNLOCK(&bta_shared);
    packer_size(&packer);
    {
        int packet_ms = packer.frames_per_packet * packer.frame_samples * 1000 / packer.rate_hz;
        btlink_set_media_cap(link, bta_media_queue_cap(packet_ms, packer.queue_ms));
    }
    bta_rate_init(&packer.rate, avdtp.bitpool_lo ? avdtp.bitpool_lo : avdtp.bitpool,
                 avdtp.bitpool_hi ? avdtp.bitpool_hi : avdtp.bitpool, sbc_encoder_bitpool(encoder), now_ms());

    bta_rate_set_ceiling(&packer.rate, avdtp.bitpool_hi ? avdtp.bitpool_hi : avdtp.bitpool, avdtp.codec.ceil);

    {
        long w = now_ms() + 1500;
        while (now_ms() < w && !(btlink_avrcp_state(link) & 1))
            if (btlink_pump(link, 20) < 0) break;
        if (!(btlink_avrcp_state(link) & 1)) {
            (void)btlink_avrcp_connect(link);
        }
    }

    bta_eq_init(&eq);
    bta_night_init(&night, sbc_cfg.sample_rate);
    bta_batt_alert_reset(&battery_alert);
    CTL_LOCK(&bta_shared);
    bta_night_set(&night, bta_shared.night);
    eq_seq = bta_shared.eq_seq;
    bta_eq_set(&eq, bta_shared.eq_on, bta_shared.eq_db, sbc_cfg.sample_rate);
    bta_shared.sample_rate = sbc_cfg.sample_rate;
    bta_shared.bitpool = avdtp.bitpool;
    snprintf(bta_shared.codec, sizeof bta_shared.codec, "%s", avdtp.codec.name ? avdtp.codec.name : "SBC");
    bta_shared.codec_avail = avdtp.codec.avail;
    CTL_UNLOCK(&bta_shared);

    write_status("connected %s", ini->name[0] ? ini->name : "-");
    ctl_set_state("streaming", ini->name);
    if (!switched) bta_notify("notify.bt_audio.connected", ini->name[0] ? ini->name : "?");

    gain_limiter_reset();
    note_event("Playing on %s", ini->name[0] ? ini->name : "the headset");

    samples = 0;
    reads_empty = 0;
    peak_seen = 0.f;
    out_peak = 0;
    xq_bad_seconds = xq_low_seconds = 0;
    xq_drops = btlink_tx_dropped(link);
    settle_seconds = 0;
    auto_full_seconds = 0;
    latency_sum = 0;
    latency_samples = 0;
    flood_seconds = 0;
    flood_stage = 0;
    start_ms = stat_ms = now_ms();
    memcpy(s_streaming_addr, ini->addr, 6);
    if (!switched) {
        s_switch_request = 0;
        s_rest_resume = s_rest_wake = s_rest_stop = 0;
    }
    s_streaming = 1;
    s_bg_page_count = 0;
    for (;;) {
        int nframes, requested_volume = -1, requested_disconnect = 0, changed = 0, requested_codec = -1;
        float peak = 0.f;
        long now, ahead_ms;

        if (bta_stop_requested()) { result = RUN_STOP; break; }
        if (btlink_pump(link, 1) < 0 || !btlink_is_up(link)) {
            int disconnect_reason = btlink_last_disc_reason();
            if (bta_drop_is_away(disconnect_reason)) {
                note_event("Headset turned off");
                set_why("away");
                result = RUN_AWAY;
            } else {
                note_event("Connection lost");
                set_why("dropped");
                result = RUN_DROPPED;
            }
            break;
        }
        if (avdtp.remote_closed || !btlink_chan_is_open(link, avdtp.media_scid)) {
            note_event("Headset stopped the audio");
            set_why("closed");
            result = RUN_DROPPED;
            break;
        }
        if (btlink_media_rebind_due(link, avdtp.media_scid))
            (void)avdtp_rebind(&avdtp);
        if (btlink_ms_since_credit(link) > 4000) {
            note_event("Connection lost");
            set_why("quiet");
            result = RUN_DROPPED;
            break;
        }

        {
            int raw_volume;
            btlink_avrcp_key_flush(link);
            raw_volume = btlink_avrcp_volume(link, &changed);
            avrcp_state = btlink_avrcp_state(link);
            CTL_LOCK(&bta_shared);
            if (bta_shared.req_reset || bta_shared.req_adapter) {
                int adapter_request = bta_shared.req_adapter;
                bta_shared.req_reset = 0;
                CTL_UNLOCK(&bta_shared);
                note_event(adapter_request ? "Switching Bluetooth adapter" : "Connection reset");
                btlink_disconnect(link);
                set_why("off");
                result = RUN_AWAY;
                break;
            }
            if (!vol_applied && (avrcp_state & 1) && (avrcp_state & 6)) {
                vol_applied = 1;
                if (bta_shared.req_hs_volume < 0) {
                    bta_shared.req_hs_volume = bta_prefs_hs_volume(&s_headset_prefs);
                    vol_auto = 1;
                }
            }
            requested_volume = bta_shared.req_hs_volume;
            bta_shared.req_hs_volume = -1;
            requested_disconnect = bta_shared.req_disconnect;
            bta_shared.req_disconnect = 0;

            if (avrcp_state & 1) bta_shared.hs_volume = raw_volume;
            else bta_shared.hs_volume = -1;
            if (requested_volume >= 0) bta_shared.hs_volume = requested_volume;

            headset_volume = (avrcp_state & 8) ? -1 :
                ((avrcp_state & 2) || requested_volume >= 0) ? bta_shared.hs_volume : -1;
            gain_pct = bta_shared.gain_pct;
            muted = bta_shared.muted;
            tone = bta_shared.tone;
            {
                int want_q;
                if (bta_shared.latency_auto != auto_latency_on) {
                    auto_latency_on = bta_shared.latency_auto;
                    bta_lat_auto_init(&latency_auto, s_has_prefs ? s_headset_prefs.lat_learned : 0);
                    auto_drops = btlink_tx_dropped(link);
                }
                want_q = auto_latency_on ? latency_auto.cur_ms :
                    bta_lat_effective(&latency_backoff, bta_shared.latency_ms);
                bta_shared.lat_auto_ms = auto_latency_on ? latency_auto.cur_ms : 0;
                if (want_q != packer.queue_ms) {
                    packer.queue_ms = want_q;
                    latency_changed = 1;
                }
            }
            if (bta_shared.codec_pref != want_codec) requested_codec = bta_shared.codec_pref;
            if (bta_shared.eq_seq != eq_seq) {
                int on = bta_shared.eq_on, db[BTA_EQ_NB];
                memcpy(db, bta_shared.eq_db, sizeof db);
                eq_seq = bta_shared.eq_seq;
                bta_eq_set(&eq, on, db, sbc_cfg.sample_rate);
            }
            if (bta_shared.night != night.on) {
                bta_night_set(&night, bta_shared.night);
                ctl_event_locked(&bta_shared, night.on ? "Night mode on" : "Night mode off");
            }
            bta_shared.night_db10 = bta_night_gain_db10(&night);
            if (s_rest_stop) {
                s_rest_stop = 0;
                rest_now = 1;
            }
            bta_shared.avrcp = avrcp_state;
            bta_shared.hs_moves = btlink_avrcp_headset_moves(link);
            btlink_avrcp_seek_volume(link, bta_shared.key_vol);
            CTL_UNLOCK(&bta_shared);
            if (changed) {
                if (s_has_prefs && requested_volume < 0 && s_headset_prefs.hs_vol != raw_volume) {
                    s_headset_prefs.hs_vol = raw_volume;
                    headset_dirty = 1;
                }
            }
            if (requested_volume >= 0) {
                btlink_avrcp_set_volume(link, requested_volume);
                if (vol_auto) {
                    vol_auto = 0;
                } else if (s_has_prefs && s_headset_prefs.hs_vol != requested_volume) {
                    s_headset_prefs.hs_vol = requested_volume;
                    prefs_save();
                }
            }
            gain_milli = ctl_effective_gain_milli(gain_pct, muted, headset_volume);
            if (latency_changed) {
                int packet_ms;
                latency_changed = 0;
                packer_size(&packer);
                packet_ms = packer.frames_per_packet * packer.frame_samples * 1000 / packer.rate_hz;
                btlink_set_media_cap(link, bta_media_queue_cap(packet_ms, packer.queue_ms));
            }
        }
        if (rest_now) {
            note_event("Rest mode, headset paused until the console wakes");
            set_why("rest");
            s_rest_resume = 1;
            result = RUN_PAUSED;
            break;
        }
        if (requested_disconnect) {
            note_event("Disconnected");
            set_why("off");
            result = RUN_PAUSED;
            break;
        }
        if (requested_codec >= 0) {
            switch_codec = requested_codec;
            switch_no_xq = s_headset_prefs.auto_no_xq;
        }
        if (switch_codec >= 0) {
            int ok;
            persist_gain_if_dirty();
            ok = codec_switch_in_place(&avdtp, link, switch_codec, switch_no_xq);
            want_codec = switch_codec;
            switch_codec = -1;
            if (ok) {
                sbc_encoder_close(encoder);
                encoder = NULL;
                switched = 1;
                goto stream_setup;
            }
            note_event("Lost the headset while changing quality, reconnecting");
            memset(&s_pending_cmd, 0, sizeof s_pending_cmd);
            s_pending_cmd.kind = CMD_RECONNECT;
            result = RUN_SWITCH;
            break;
        }
        if (s_switch_request) {
            int paired_index = paired_find(s_paired_devices, s_paired_count, s_switch_addr);
            long age = acl_track_request_age(s_switch_addr, now_ms());
            if (paired_index >= 0 && age >= 0 && age < ACL_REQ_PENDING_MS) {
                const char *next_name = s_paired_devices[paired_index].name[0] ?
                    s_paired_devices[paired_index].name : "the other headset";
                memcpy(switch_from, ini->addr, 6);
                note_event("Switching to %s, %s disconnected", next_name,
                           ini->name[0] ? ini->name : "the headset");
                result = RUN_SWITCH_IN;
                break;
            }
            s_switch_request = 0;
        }

        now = now_ms();
        ahead_ms = samples * 1000L / sbc_cfg.sample_rate - (now - start_ms);
        if (ahead_ms > 40) {
            (void)btlink_pump(link, (int)(ahead_ms - 40 > 10 ? 10 : ahead_ms - 40));
            continue;
        }
        if (ahead_ms < -300) {
            start_ms = now - samples * 1000L / sbc_cfg.sample_rate;
        }

        nframes = avcap2_session_read_s16(capture, pcm, PCM_CAP_FRAMES, &peak);
        if (nframes > 0) {
            if (peak > peak_seen) peak_seen = peak;
        } else {
            if (nframes == 0) reads_empty++;
            if (ahead_ms > 0) { usleep(1000); continue; }
            nframes = PCM_CAP_FRAMES / 4;
            memset(pcm, 0, (size_t)nframes * 2 * sizeof(int16_t));
        }
        if (tone) {
            fill_sine_1k(pcm, nframes, sbc_cfg.sample_rate, &sine_phase);
            if (muted) memset(pcm, 0, (size_t)nframes * 4);
            out_peak = muted ? 0 : 500;
        } else {
            int output_peak;
            bta_night_process(&night, pcm, nframes);
            output_peak = gain_apply_soft_eq(pcm, nframes * 2, gain_milli, &eq);
            if (output_peak > out_peak) out_peak = output_peak;
        }
        if (!packer_feed(&packer, pcm, nframes)) break;
        samples += nframes;

        if (now - stat_ms >= 1000) {
            {
                int packet_ms = packer.frames_per_packet * packer.frame_samples * 1000 / packer.rate_hz;
                int queue_x10 = packer.backlog_count > 0 ? (int)(packer.backlog_sum * 10 / packer.backlog_count) : 0;

                static unsigned char sink_addr[6];
                static int sink_last_x10;
                int sink_x10 = avdtp.delay_on ? avdtp.sink_delay_x10 : 0;
                if (memcmp(sink_addr, ini->addr, 6)) {
                    memcpy(sink_addr, ini->addr, 6);
                    sink_last_x10 = 0;
                }
                if (sink_x10 > 0) sink_last_x10 = sink_x10;
                else sink_x10 = sink_last_x10;
                bta_latency_estimate(&latency, packet_ms, queue_x10, (int)btlink_acl_gap_avg(link), sink_x10);
                packer.backlog_sum = packer.backlog_count = 0;
            }

            CTL_LOCK(&bta_shared);
            bta_shared.pkts = packer.packets;
            bta_shared.frames = packer.frames;
            bta_shared.empty_reads = reads_empty;
            bta_shared.peak_milli = (int)(peak_seen * 1000.f);
            bta_shared.out_peak_milli = out_peak;
            bta_shared.backlog = btlink_tx_backlog(link);
            bta_shared.bitpool = sbc_encoder_bitpool(encoder);
            bta_shared.per_packet = packer.frames_per_packet;
            bta_shared.dropped = btlink_tx_dropped(link);
            bta_shared.bitpool_lo = packer.rate.lo;
            bta_shared.bitpool_hi = packer.rate.hi;
            bta_shared.uptime_s = (now - start_ms) / 1000;
            bta_shared.lat_total = latency.total_ms;
            bta_shared.lat_capture = latency.capture_ms;
            bta_shared.lat_packet = latency.packet_ms;
            bta_shared.lat_queue = latency.queue_ms;
            bta_shared.lat_radio = latency.radio_ms;
            bta_shared.lat_sink = latency.sink_ms;
            bta_shared.lat_sink_reported = latency.sink_reported;
            {
                int rssi, lqv, dpm = bta_linkq_drops_per_min(&link_quality, btlink_tx_dropped(link), now);
                btlink_link_quality(link, &rssi, &lqv);
                bta_shared.battery = btlink_avrcp_battery(link);
                bta_shared.batt_pct = btlink_hfp_battery(link);
                bta_shared.batt_src = btlink_hfp_battery_src(link);
                {
                    static const btlink *volume_query_link;
                    static unsigned long volume_query_polls, volume_query_reports;
                    static long volume_query_page_at, volume_query_report_at, volume_query_last_at;
                    unsigned long commands, responses, reports;
                    int registration_refused;
                    if (volume_query_link != link) {
                        volume_query_link = link;
                        volume_query_polls = bta_shared.status_polls;
                        volume_query_reports = 0;
                        volume_query_page_at = 0;
                        volume_query_report_at = now;
                        volume_query_last_at = now;
                    }
                    if (bta_shared.status_polls != volume_query_polls) {
                        volume_query_polls = bta_shared.status_polls;
                        volume_query_page_at = now;
                    }
                    btlink_avrcp_stats(link, &commands, &responses, &reports,
                                       &registration_refused);
                    if (reports != volume_query_reports) {
                        volume_query_reports = reports;
                        volume_query_report_at = now;
                    }
                    if (volume_query_page_at &&
                        now - volume_query_page_at < BTA_VOLQ_PAGE_MS &&
                        now - volume_query_report_at >= BTA_VOLQ_MS &&
                        now - volume_query_last_at >= BTA_VOLQ_MS &&
                        btlink_avrcp_requery(link))
                        volume_query_last_at = now;
                    diag_set("avrcp", "rx commands %lu, responses %lu, volume reports %lu%s",
                             commands, responses, reports,
                             registration_refused ?
                             ", headset refused volume registration" : "");
                }
                {
                    static const btlink *battery_link;
                    static long battery_since;
                    if (battery_link != link) {
                        battery_link = link;
                        battery_since = now;
                    }
                    bta_shared.batt_none = bta_shared.batt_pct < 0 &&
                        bta_shared.battery < 0 &&
                        now - battery_since > BTA_BATT_WAIT_MS;
                }
                {
                    int battery_status = bta_shared.battery;
                    int battery_level = bta_shared.batt_pct >= 0 ?
                        bta_shared.batt_pct : avrcp_battery_level(battery_status);
                    int warning = bta_batt_alert_step(&battery_alert, battery_level,
                                                      battery_status == AVRCP_BATT_EXTERNAL ||
                                                      battery_status == AVRCP_BATT_FULL);
                    if (warning) {
                        char event[BTA_EVENT_LEN];
                        bta_shared.batt_alert = warning;
                        bta_shared.batt_alert_seq++;
                        snprintf(event, sizeof event, "Headset battery at %d%%", warning);
                        ctl_event_locked(&bta_shared, event);
                    }
                }
                bta_shared.link_rssi = rssi;
                bta_shared.link_lq = lqv;
                bta_shared.drops_min = dpm;
                {
                    int overflow = btlink_tx_backlog(link) > BTA_RATE_SLACK ?
                        btlink_tx_backlog(link) - BTA_RATE_SLACK : 0;
                    bta_shared.link_score = bta_linkq_score(rssi, lqv, dpm, overflow,
                                                            btlink_media_cap(link));
                }
                if (auto_latency_on) {
                    long dropped_total = btlink_tx_dropped(link);
                    int auto_changed, previous_ms = latency_auto.cur_ms;
                    int previous_link_bad = latency_auto.link_bad, reverted = 0;

                    if (dropped_total > auto_drops &&
                        btlink_tx_backlog(link) >= btlink_media_cap(link) - 1) {
                        if (++auto_full_seconds >= 5) {
                            (void)btlink_media_trim(link, btlink_media_cap(link) / 2);
                            auto_full_seconds = 0;
                        }
                    } else {
                        auto_full_seconds = 0;
                    }
                    (void)bta_lat_auto_tick(&latency_auto,
                                            dropped_total >= auto_drops ?
                                            (int)(dropped_total - auto_drops) : 0,
                                            &auto_changed);
                    auto_drops = dropped_total;
                    bta_shared.lat_auto_ms = latency_auto.cur_ms;
                    if (latency_auto.link_bad && !previous_link_bad)
                        ctl_event_locked(&bta_shared,
                                         "Dropouts come from the link, not the buffer");
                    if (latency_auto.recover) {
                        char event[BTA_EVENT_LEN];
                        (void)btlink_media_trim(link, btlink_media_cap(link) / 2);
                        latency_auto.recover = 0;
                        auto_full_seconds = 0;
                        reverted = 1;
                        snprintf(event, sizeof event, "Audio dropped at %d ms, back to %d ms (Auto)",
                                 previous_ms, latency_auto.cur_ms);
                        ctl_event_locked(&bta_shared, event);
                    }
                    if (auto_changed) {
                        if (auto_changed > 0 && !reverted) {
                            char event[BTA_EVENT_LEN];
                            snprintf(event, sizeof event,
                                     "Audio dropped, latency raised to %d ms (Auto)",
                                     latency_auto.cur_ms);
                            ctl_event_locked(&bta_shared, event);
                        }
                        {
                            int keep = latency_auto.link_bad ||
                                latency_auto.cur_ms > BTA_LAT_AUTO_TRUST_MS ? 0 : latency_auto.cur_ms;
                            if (s_has_prefs && s_headset_prefs.lat_learned != keep) {
                                s_headset_prefs.lat_learned = keep;
                                headset_dirty = 1;
                            }
                        }
                    }
                }
                {
                    int flood = dpm >= 180 && (rssi == 0 || rssi > -70);
                    if (!flood) {
                        flood_seconds = 0;
                        flood_stage = 0;
                    } else if (++flood_seconds == 10 && flood_stage == 0) {
                        (void)btlink_media_trim(link, btlink_media_cap(link) / 2);
                        bta_tune_init(&packer.tune);
                        packer_size(&packer);
                        flood_stage = 1;
                        ctl_event_locked(&bta_shared, "Audio keeps dropping, resetting the audio queue");
                    } else if (flood_seconds >= 30 && flood_stage == 1) {
                        flood_stage = 2;
                        if (flood_restarts < 2 && switch_codec < 0) {
                            flood_restarts++;
                            switch_codec = avdtp.codec.codec;
                            switch_no_xq = s_headset_prefs.auto_no_xq;
                            ctl_event_locked(&bta_shared, "Audio keeps dropping, restarting the stream");
                        }
                    }
                }
                if (auto_latency_on) {
                    bta_lat_backoff_init(&latency_backoff);
                    bta_shared.lat_backoff_ms = 0;
                } else {
                    int was = latency_backoff.extra_ms;
                    (void)bta_lat_backoff_tick(&latency_backoff, bta_shared.latency_ms, dpm);
                    if (latency_backoff.extra_ms != was) {
                        char event[BTA_EVENT_LEN];
                        bta_shared.lat_backoff_ms = latency_backoff.extra_ms;
                        if (latency_backoff.extra_ms > was) {
                            snprintf(event, sizeof event,
                                     "Weak signal, latency raised by %d ms for now",
                                     latency_backoff.extra_ms);
                        } else if (latency_backoff.extra_ms) {
                            snprintf(event, sizeof event,
                                     "Signal better, latency %d ms above your setting",
                                     latency_backoff.extra_ms);
                        } else {
                            snprintf(event, sizeof event,
                                     "Signal good, latency back to your setting");
                        }
                        ctl_event_locked(&bta_shared, event);
                    }
                }
                if (packer.queue_ms != BTA_QUEUE_LOW_MS) {
                    latency_sum = 0;
                    latency_samples = 0;
                } else if (now - start_ms > 8000) {
                    latency_sum += latency.total_ms;
                    if (++latency_samples >= 5) {
                        bta_shared.lat_normal_ms = (int)(latency_sum / latency_samples);
                        latency_sum = 0;
                        latency_samples = 0;
                    }
                }
            }
            CTL_UNLOCK(&bta_shared);
            if (headset_dirty) {
                headset_dirty = 0;
                prefs_save();
            }
            tune_link(&packer, now);
            if (bta_rate_settled(&packer.rate, now)) {
                int bitpool = sbc_encoder_bitpool(encoder);
                if (bitpool > 0 &&
                    (bitpool != s_headset_prefs.held_bp ||
                     avdtp.codec.codec != s_headset_prefs.held_codec)) {
                    if (++settle_seconds >= 15) {
                        s_headset_prefs.held_codec = avdtp.codec.codec;
                        s_headset_prefs.held_bp = bitpool;
                        prefs_save();
                    }
                }
            } else {
                settle_seconds = 0;
            }
            if (want_codec == BTA_CODEC_AUTO && avdtp.codec.codec == BTA_CODEC_SBC_XQ) {
                long drops = btlink_tx_dropped(link);
                xq_bad_seconds = (drops > xq_drops && packer.rate.cur <= packer.rate.lo + 2) ? xq_bad_seconds + 1 : 0;
                xq_drops = drops;

                xq_low_seconds = packer.rate.cur < BTA_XQ_LOW_BP ? xq_low_seconds + 1 : 0;
                if (xq_low_seconds >= 30) {
                    CTL_LOCK(&bta_shared);
                    bta_shared.xq_low = 1;
                    CTL_UNLOCK(&bta_shared);
                    xq_bad_seconds = 10;
                }
                if (xq_bad_seconds >= 10) {
                    note_event("Best quality was unstable, using standard quality for this headset");
                    s_headset_prefs.auto_no_xq = 1;
                    prefs_save();
                    switch_codec = BTA_CODEC_AUTO;
                    switch_no_xq = 1;
                    xq_bad_seconds = 0;
                }
            }
            peak_seen = 0.f;
            out_peak = 0;
            stat_ms = now;
            persist_gain_if_dirty();
            {
                bta_cmd command;
                if (poll_cmd(&command, ini)) {
                    int same = command.kind == CMD_ADDR &&
                               !memcmp(command.addr, ini->addr, 6);
                    if (command.kind == CMD_FORGET_CUR) {
                        note_event("Disconnecting %s to forget it",
                                   ini->name[0] ? ini->name : "the headset");
                        memcpy(forget_addr, command.addr, 6);
                        result = RUN_FORGOT;
                        break;
                    }
                    if (command.kind == CMD_SCAN) {
                        if (command.user)
                            note_event("Disconnect %s first to add a new headset",
                                       ini->name[0] ? ini->name : "the headset");
                    } else if (command.kind != CMD_NONE && !same) {
                        if (command.kind == CMD_ADDR) want_device(command.addr);
                        s_pending_cmd = command;
                        result = RUN_SWITCH;
                        break;
                    }
                }
            }
        }
    }
    if (result == RUN_DROPPED || result == RUN_AWAY) {
        write_status("disconnected");
        ctl_set_state("disconnected", ini->name);
    }

done:
    if (capture) avcap2_session_close(capture);
    if (encoder) sbc_encoder_close(encoder);
    if (avdtp.link) avdtp_teardown(&avdtp);
    if (link) {
        btlink_disconnect(link);
        if ((result == RUN_SWITCH || result == RUN_SWITCH_IN || result == RUN_PAUSED) && ini->ok)
            bta_dropped_note(&s_dropped, ini->addr, now_ms());
        if (result == RUN_SWITCH || result == RUN_SWITCH_IN) {
            if (!btlink_last_close_confirmed()) usleep(1000 * 1000);
        }
        btlink_destroy(link);
    }
    s_streaming = 0;
    set_target(NULL);
    if (result == RUN_DROPPED || result == RUN_AWAY || result == RUN_PAUSED || result == RUN_SWITCH_IN) {
        if (ini->ok) acl_track_request_clear(ini->addr);
        s_avdtp_fail_ms = 0;
        s_has_kept_link = 0;
        s_codec_switch.step = BTA_CS_IDLE;
    }
    if (result == RUN_FORGOT) {
        forget_device(forget_addr, ini, 1);
        note_event("Forgot the headset");
        memset(&s_pending_cmd, 0, sizeof s_pending_cmd);
        s_pending_cmd.kind = CMD_SCAN;
        write_status("scanning");
        ctl_set_state("scanning", NULL);
        CTL_LOCK(&bta_shared);
        bta_shared.device[0] = 0;
        CTL_UNLOCK(&bta_shared);
    }
    if (result == RUN_SWITCH_IN) {
        int paired_index = paired_find(s_paired_devices, s_paired_count, s_switch_addr);
        hold_add(switch_from, 0);
        s_switch_request = 0;
        result = RUN_SWITCH;
        if (paired_index >= 0) {
            headset_ini next_device = s_paired_devices[paired_index];
            btlink *next_link = NULL;
            unsigned next_psm = 0;
            next_device.ok = next_device.have_addr = 1;
            set_target(next_device.addr);
            if (listen_saved(hci, &next_device, &next_link, &next_psm, 3000)) {
                *ini = next_device;
                keep_identity(ini);
                (void)headset_ini_save(ini);
                remember_device(ini);
                publish_saved(ini);
                s_ready_link = next_link;
                s_ready_link_psm = next_psm;
            } else {
                memset(&s_pending_cmd, 0, sizeof s_pending_cmd);
                s_pending_cmd.kind = CMD_ADDR;
                memcpy(s_pending_cmd.addr, next_device.addr, 6);
            }
            set_target(NULL);
        }
        if (!s_ready_link) {
            write_status("disconnected %s", ini->name[0] ? ini->name : "-");
            publish_saved(NULL);
            ctl_set_state("connecting", NULL);
        }
    } else if (result == RUN_SWITCH) {
        write_status("disconnected %s", ini->name[0] ? ini->name : "-");
        publish_saved(NULL);
        ctl_set_state("connecting", NULL);
    }
    if (result != RUN_STOP && bta_stop_requested()) result = RUN_STOP;
    return result;
}

static void bt_failed_wait(const char *status)
{
    long until = now_ms() + 30000;
    write_status("%s", status);
    while (!bta_stop_requested() && now_ms() < until) usleep(500 * 1000);
}

static int gentle_rejoin_session(hci_t hci, headset_ini *ini);
static int gentle_rejoin_loop(hci_t hci, headset_ini *ini);
static int gentle_rejoin(hci_t hci, headset_ini *ini)
{
    int result;
    memcpy(s_rejoin_target, ini->addr, 6);
    s_rejoining = 1;
    result = gentle_rejoin_session(hci, ini);
    s_rejoining = 0;
    return result;
}

static int gentle_rejoin_session(hci_t hci, headset_ini *ini)
{
    int result;
    btlink_page_scan_hold(hci, 1);
    result = gentle_rejoin_loop(hci, ini);
    if (!transport_dead(hci)) btlink_page_scan_hold(hci, 0);
    return result;
}

static int gentle_rejoin_loop(hci_t hci, headset_ini *ini)
{
    note_event("Waiting for the headset to come back");
    write_status("disconnected waiting for %s", ini->name[0] ? ini->name : "-");
    ctl_set_state("disconnected", ini->name);
    (void)woke_up();
    for (;;) {
        int listen_ms, left, sit_only, reconnected;
        if (bta_stop_requested()) return 0;
        if (transport_dead(hci)) return 0;
        if (woke_up()) {
            note_event("Console woke up, looking for the headset");
            s_bg_page_count = 0;
        }
        {
            int connect_requested = 0, reset_requested = 0;
            CTL_LOCK(&bta_shared);
            reset_requested = bta_shared.req_reset;
            if (bta_shared.req_adapter) {
                CTL_UNLOCK(&bta_shared);
                return 0;
            }
            CTL_UNLOCK(&bta_shared);
            if (reset_requested) return 0;
            {
                int paused;
                CTL_LOCK(&bta_shared);
                paused = bta_shared.paused || bta_shared.req_disconnect;
                bta_shared.req_disconnect = 0;
                if (paused) bta_shared.paused = 1;
                CTL_UNLOCK(&bta_shared);
                if (paused) {
                    note_event("Disconnected");
                    set_why("off");
                    if (ini->ok) hold_add(ini->addr, 1);
                    return 0;
                }
            }
            CTL_LOCK(&bta_shared);
            connect_requested = bta_shared.req_connect;
            bta_shared.req_connect = 0;
            if (connect_requested) bta_shared.paused = 0;
            CTL_UNLOCK(&bta_shared);
            if (connect_requested && !s_pending_cmd.kind) {
                (void)poll_cmd(&s_pending_cmd, ini);
                if (!s_pending_cmd.kind) s_hold_count = 0;
            }
            if (!connect_requested && poll_cmd(&s_pending_cmd, ini)) connect_requested = 1;
            if (connect_requested) {
                s_user_connect = 1;
                if (s_pending_cmd.kind != CMD_SCAN) s_bg_page_count = 0;
                return 2;
            }
        }
        sit_only = !bta_re_paging(s_bg_page_count);
        listen_ms = sit_only ? 8000 : bta_re_listen_ms(s_bg_page_count);
        for (left = listen_ms; left > 0; ) {
            int slice = left > 5000 ? 5000 : left;
            if (listen_any_saved(hci, ini, &s_ready_link, &s_ready_link_psm, slice)) {
                note_event("Headset reconnected");
                return 1;
            }
            (void)woke_up();
            if (bta_stop_requested() || cmd_waiting()) break;
            left -= slice;
            if (sit_only) break;
        }
        if (bta_stop_requested()) return 0;
        if (cmd_waiting()) continue;
        if (sit_only) continue;
        s_bg_page_count++;
        s_user_connect = 0;
        s_bg_paging = 1;
        btlink_page_scan_hold(hci, 0);
        reconnected = try_saved(hci, ini, &s_ready_link, &s_ready_link_psm, BTA_PAGE_MS);
        s_bg_paging = 0;
        (void)woke_up();
        if (!reconnected && !bta_stop_requested() && !transport_dead(hci))
            btlink_page_scan_hold(hci, 1);
        if (reconnected) {
            note_event("Headset reconnected");
            return 1;
        }
    }
}

static void listen_window_end(void)
{
    if (s_listen_until > 0) {
        s_listen_last_end = now_ms();
    }
    s_listen_until = 0;
    hci_usb_hint(s_streaming, s_has_target, s_rejoining);
}

static void listen_window_tick(const headset_ini *ini)
{
    long now = now_ms(), page_seen_ms;
    int page_open, blocked, paused;
    CTL_LOCK(&bta_shared);
    page_seen_ms = bta_shared.page_seen_ms;
    paused = bta_shared.paused;
    CTL_UNLOCK(&bta_shared);
    page_open = page_seen_ms && now - page_seen_ms < BTA_LW_SEEN_MS;
    blocked = !ini->ok || !ini->have_addr || paused || held(ini->addr) || cmd_waiting() ||
              access(AUTO_OFF_FILE, F_OK) == 0;
    if (s_listen_until > 0) {
        if (!page_open) {
            listen_window_end();
        } else if (blocked) {
            listen_window_end();
        } else if (now >= s_listen_until) {
            listen_window_end();
            s_listen_used = 1;
        }
        return;
    }
    if (!page_open) {
        s_listen_used = 0;
        return;
    }
    if (s_listen_used || blocked) return;
    if (s_listen_last_end && now - s_listen_last_end < BTA_LW_REARM_MS) return;
    s_listen_until = now + BTA_LW_MS;
    hci_usb_hint(s_streaming, s_has_target, 1);
}

static void refresh_adapter_picks(void)
{
    struct hci_usb_adapter list[BTA_BT_NODES_MAX];
    int count, i, out_count;

    count = hci_usb_list_adapters(list, BTA_BT_NODES_MAX);
    CTL_LOCK(&bta_shared);
    out_count = 0;
    for (i = 0; i < count && out_count < BTA_BT_NODES_MAX; i++) {
        const char *node = list[i].path;
        if (!strncmp(node, "/dev/", 5)) node += 5;
        snprintf(bta_shared.bt_nodes[out_count], sizeof bta_shared.bt_nodes[0],
                 "%s", node);
        snprintf(bta_shared.bt_adapters[out_count].node,
                 sizeof bta_shared.bt_adapters[0].node, "%s", node);
        snprintf(bta_shared.bt_adapters[out_count].label,
                 sizeof bta_shared.bt_adapters[0].label, "%s", list[i].label);
        bta_shared.bt_adapters[out_count].vid = list[i].vid;
        bta_shared.bt_adapters[out_count].pid = list[i].pid;
        bta_shared.bt_adapters[out_count].internal = list[i].internal;
        out_count++;
    }
    bta_shared.bt_nodes_n = out_count;
    bta_shared.bt_adapters_n = out_count;
    CTL_UNLOCK(&bta_shared);
}

static void note_adapter(void)
{
    int vid = -1, pid = -1;
    refresh_adapter_picks();
    CTL_LOCK(&bta_shared);
    bta_shared.bt_external = hci_usb_is_external();
    snprintf(bta_shared.bt_node, sizeof bta_shared.bt_node, "%s", hci_usb_node());
    bta_adapter_pref_word(bta_shared.bt_pref, (int)sizeof bta_shared.bt_pref);
    if (hci_usb_chip(&vid, &pid)) {
        bta_shared.chip_vid = vid;
        bta_shared.chip_pid = pid;
    } else {
        bta_shared.chip_vid = -1;
        bta_shared.chip_pid = -1;
    }
    CTL_UNLOCK(&bta_shared);
}

static int reopen_bt(hci_t *hci, a2dp_session **a2dp, a2dp_open_opts *opts, headset_ini *ini)
{
    int attempt = 0;
    char why[160];
    note_event("Bluetooth adapter reset, starting it again");
    write_status("reconnecting");
    ctl_set_state("reconnecting", NULL);
    if (*a2dp) a2dp_close(*a2dp);
    *a2dp = NULL;
    if (hci->ops && hci->ops->close) hci->ops->close(hci->ctx);
    memset(hci, 0, sizeof *hci);
    CTL_LOCK(&bta_shared);
    bta_shared.chip_vid = -1;
    bta_shared.chip_pid = -1;
    bta_shared.bt_node[0] = 0;
    bta_adapter_pref_word(bta_shared.bt_pref, (int)sizeof bta_shared.bt_pref);
    CTL_UNLOCK(&bta_shared);
    while (!bta_stop_requested()) {
        int delay_left, adapter_request = 0;
        CTL_LOCK(&bta_shared);
        adapter_request = bta_shared.req_adapter;
        if (adapter_request) {
            bta_shared.req_adapter = 0;
            bta_adapter_pref_word(bta_shared.bt_pref, (int)sizeof bta_shared.bt_pref);
        }
        CTL_UNLOCK(&bta_shared);
        if (adapter_request) attempt = 0;
        delay_left = bta_reopen_delay_ms(attempt++);
        while (delay_left > 0 && !bta_stop_requested()) {
            CTL_LOCK(&bta_shared);
            adapter_request = bta_shared.req_adapter;
            CTL_UNLOCK(&bta_shared);
            if (adapter_request) break;
            usleep(250 * 1000);
            delay_left -= 250;
        }
        if (bta_stop_requested()) break;
        if (adapter_request) continue;
        if (!hci_usb_open(hci)) {
            char node[32];
            int selection;
            if (attempt == 1 || attempt % 12 == 0) refresh_adapter_picks();
            selection = bta_adapter_selection(node, (int)sizeof node);
            if (selection == BTA_SEL_NODE && attempt == 1)
                note_event("That USB node is not a Bluetooth adapter");
            continue;
        }
        note_adapter();
        if (!bt_adapter_bringup(*hci, hci_usb_is_external(), why, (int)sizeof why)) {
            if (hci->ops && hci->ops->close) hci->ops->close(hci->ctx);
            memset(hci, 0, sizeof *hci);
            continue;
        }
        if (ini->have_addr) memcpy(opts->prefer_addr, ini->addr, 6);
        *a2dp = a2dp_open(*hci, opts);
        if (*a2dp) {
            if (!hci_usb_is_external())
                bta_host_bdaddr_learn_console(*hci);
            note_event("Bluetooth is back");
            (void)diag_save();
            return 1;
        }
        if (hci->ops && hci->ops->close) hci->ops->close(hci->ctx);
        memset(hci, 0, sizeof *hci);
    }
    return 0;
}

static int post_cmd(const char *line, int leaves_pause)
{
    FILE *file = fopen(SELECT_TXT ".tmp", "w");
    if (!file) return 0;
    fprintf(file, "%s\n", line);
    fclose(file);
    if (rename(SELECT_TXT ".tmp", SELECT_TXT) != 0) return 0;
    CTL_LOCK(&bta_shared);
    bta_shared.cmd_seq++;
    if (leaves_pause) {
        bta_shared.paused = 0;
        bta_shared.req_disconnect = 0;
    }
    CTL_UNLOCK(&bta_shared);
    return 1;
}

static int address_ok(const char *address)
{
    int i;
    if (!address) return 0;
    for (i = 0; i < 17; i++) {
        char character = address[i];
        int is_hex = (character >= '0' && character <= '9') ||
                     (character >= 'A' && character <= 'F') ||
                     (character >= 'a' && character <= 'f');
        if ((i % 3 == 2) ? character != ':' : !is_hex) return 0;
    }
    return address[17] == 0;
}

int bta_engine_scan(void) { return post_cmd("scanu", 1); }

int bta_engine_reconnect(void) { return post_cmd("reconnect", 1); }

int bta_engine_connect(const char *address)
{
    return address_ok(address) && post_cmd(address, 1);
}

int bta_engine_forget(const char *address)
{
    char line[32];
    if (!address_ok(address)) return 0;
    snprintf(line, sizeof line, "forget %s", address);
    return post_cmd(line, 0);
}

int bta_engine_disconnect(void)
{
    CTL_LOCK(&bta_shared);
    bta_shared.req_disconnect = 1;
    bta_shared.paused = 1;
    CTL_UNLOCK(&bta_shared);
    return 1;
}

int bta_engine_set_volume(int percent)
{
    int done = 0;
    CTL_LOCK(&bta_shared);
    if (!strcmp(bta_shared.state, "streaming")) {
        switch (bta_volume_mode(bta_shared.avrcp, bta_shared.frames)) {
        case BTA_VOLUME_ABSOLUTE:
            bta_shared.req_hs_volume = bta_shared.hs_volume = bta_volume_from_percent(percent);
            done = 1;
            break;
        case BTA_VOLUME_SOFTWARE:
            bta_shared.gain_pct = bta_gain_from_percent(percent);
            bta_shared.gain_dirty = 1;
            done = 1;
            break;
        default:
            break;
        }
    }
    CTL_UNLOCK(&bta_shared);
    return done;
}

static const char *adapter_word(int choice)
{
    return choice == 1 ? "internal" : choice == 2 ? "usb" : "auto";
}

int bta_engine_set_adapter(int choice)
{
    char now[20];
    bta_adapter_pref_word(now, (int)sizeof now);
    if (!strcmp(now, adapter_word(choice))) return 1;
    if (!bta_adapter_pref_set(adapter_word(choice))) return 0;
    CTL_LOCK(&bta_shared);
    bta_adapter_pref_word(bta_shared.bt_pref, (int)sizeof bta_shared.bt_pref);
    bta_shared.req_adapter = 1;
    CTL_UNLOCK(&bta_shared);
    return 1;
}

void bta_engine_prepare(int adapter_choice)
{
    (void)mkdir(STATE_DIR, 0755);
    (void)bta_adapter_pref_set(adapter_word(adapter_choice));
    unlink(DEVICES_JSON);
    unlink(SELECT_TXT);
    ctl_init(&bta_shared);
    snprintf(bta_shared.devices_path, sizeof bta_shared.devices_path, "%s", DEVICES_JSON);
    snprintf(bta_shared.select_path, sizeof bta_shared.select_path, "%s", SELECT_TXT);
    snprintf(bta_shared.saved_path, sizeof bta_shared.saved_path, "%s", SAVED_JSON);
    bta_shared.gain_pct = read_gain_pct();
    bta_shared.key_vol = read_key_vol();
    bta_shared.latency_ms = BTA_LAT_DEFAULT_MS;
    bta_adapter_pref_word(bta_shared.bt_pref, (int)sizeof bta_shared.bt_pref);
}

void bta_engine_run(void)
{
    hci_t hci;
    a2dp_session *a2dp = NULL;
    a2dp_open_opts opts;
    headset_ini ini;
    char why[160] = "";
    const char *failed = NULL;

    bta_rtl_ensure_firmware();
    diag_init(DIAG_PATH);
    {
        char chip_text[32] = "";
        FILE *chip_file = fopen(CHIP_PATH, "r");
        if (chip_file) {
            if (!fgets(chip_text, (int)sizeof chip_text, chip_file)) chip_text[0] = 0;
            fclose(chip_file);
            btchip_set_override(btchip_parse_override(chip_text));
        }
    }
    a2dp_inquiry_abort = cmd_waiting;
    a2dp_inquiry_progress = inquiry_progress;
    btlink_abort_connect = connect_abort;
    btlink_press_is_for = press_is_for;
    btlink_saved_peer = saved_peer;
    hci_usb_conn_req_hook = conn_req_hook;
    btlink_on_acl_up = on_acl_up;

    sysinfo_collect();
    (void)avcap2_probe();
    (void)hci_usb_survey();
    refresh_adapter_picks();
    (void)bta_rest_sys_avail();
    s_rest_thread_started = pthread_create(&s_rest_thread, NULL, rest_thread, NULL) == 0;
    (void)diag_save();

    (void)headset_ini_load(&ini);
    s_paired_count = paired_load(PAIRED_INI, s_paired_devices, PAIRED_MAX);
    if (ini.ok && paired_find(s_paired_devices, s_paired_count, ini.addr) < 0) {
        s_paired_devices[s_paired_count < PAIRED_MAX ? s_paired_count++ : PAIRED_MAX - 1] = ini;
        paired_save(PAIRED_INI, s_paired_devices, s_paired_count);
    }
    if (!ini.ok && s_paired_count) use_saved(0, &ini);
    publish_saved(&ini);

    memset(&hci, 0, sizeof hci);
    if (!hci_usb_open(&hci)) {
        (void)diag_save();
        bta_notify("notify.bt_audio.no_adapter", NULL);
        failed = "error hci-open-failed";
        goto out;
    }
    note_adapter();
    if (!bt_adapter_bringup(hci, hci_usb_is_external(), why, (int)sizeof why)) {
        diag_set("bt adapter", "%s", why[0] ? why : "setup failed");
        (void)diag_save();
        bta_notify("notify.bt_audio.adapter_failed", NULL);
        failed = "error adapter-setup-failed";
        goto close_hci;
    }
    {
        int vid, pid;
        if (hci_usb_chip(&vid, &pid)) {
            CTL_LOCK(&bta_shared);
            bta_shared.chip_vid = vid;
            bta_shared.chip_pid = pid;
            CTL_UNLOCK(&bta_shared);
        }
        (void)diag_save();
    }

    memset(&opts, 0, sizeof opts);
    opts.inquiry_seconds = 3;
    if (ini.have_addr) memcpy(opts.prefer_addr, ini.addr, 6);
    a2dp = a2dp_open(hci, &opts);
    if (!a2dp) {
        diag_set("bt setup", "FAILED (a2dp_open)");
        (void)diag_save();
        bta_notify("notify.bt_audio.adapter_failed", NULL);
        failed = "error controller-setup-failed";
        goto close_hci;
    }
    if (!hci_usb_is_external())
        bta_host_bdaddr_learn_console(hci);
    hci_scan_check(hci);

    for (;;) {
        int session_result, paused, want_adapter = 0;
        CTL_LOCK(&bta_shared);
        want_adapter = bta_shared.req_adapter;
        if (want_adapter) bta_shared.req_adapter = 0;
        CTL_UNLOCK(&bta_shared);
        if (want_adapter || transport_dead(hci)) {
            CTL_LOCK(&bta_shared);
            paused = bta_shared.paused;
            CTL_UNLOCK(&bta_shared);
            if (want_adapter) note_event("Switching Bluetooth adapter");
            if (!reopen_bt(&hci, &a2dp, &opts, &ini)) break;
            (void)headset_ini_load(&ini);
            s_rest_resume = s_rest_wake = 0;
            if (ini.ok && !paused && !held(ini.addr)) {
                memset(&s_pending_cmd, 0, sizeof s_pending_cmd);
                s_pending_cmd.kind = CMD_RECONNECT;
                if (want_adapter) s_user_connect = 1;
            }
        }
        session_result = run_session(a2dp, hci, &ini);
        persist_gain_if_dirty();
        if (session_result == RUN_STOP) break;
        if (session_result == RUN_SWITCH || session_result == RUN_FORGOT) continue;
        {
            int adapter_request = 0;
            CTL_LOCK(&bta_shared);
            adapter_request = bta_shared.req_adapter;
            CTL_UNLOCK(&bta_shared);
            if (adapter_request) continue;
        }
        CTL_LOCK(&bta_shared);
        paused = bta_shared.paused;
        bta_shared.req_connect = 0;
        CTL_UNLOCK(&bta_shared);

        if ((session_result == RUN_PAUSED || paused) && ini.ok && !s_rest_resume) hold_add(ini.addr, 1);
        if (session_result == RUN_DROPPED) {
            s_want_until = 0;
            bta_notify("notify.bt_audio.lost", NULL);
        }

        if (session_result == RUN_DROPPED && !paused && ini.ok && !held(ini.addr)) {
            int rejoin_result = gentle_rejoin(hci, &ini);
            if (rejoin_result == 1) continue;
            if (bta_stop_requested()) break;
            if (rejoin_result == 2) {
                (void)headset_ini_load(&ini);
                continue;
            }
        }
        publish_saved(NULL);
        if (session_result == RUN_PAUSED || paused || session_result == RUN_DROPPED ||
            session_result == RUN_AWAY || !bta_shared.detail[0] ||
            strncmp(bta_shared.detail, "error", 5)) {
            write_status("disconnected");
            ctl_set_state("disconnected", NULL);
        } else {
            ctl_set_state("error", NULL);
        }
        CTL_LOCK(&bta_shared);
        bta_shared.device[0] = 0;
        CTL_UNLOCK(&bta_shared);
        if (s_paired_count || ini.ok) btlink_page_scan_hold(hci, 1);
        {
            long idle_t0 = now_ms();
            long next_auto = now_ms() + bta_auto_gap_ms(s_bg_page_count);
            long window = 600000;
            int auto_ok = session_result != RUN_AWAY;
            (void)woke_up();
            s_listen_used = 0;
            for (;;) {
                int connect_requested;
                if (bta_stop_requested()) break;
                if (transport_dead(hci)) break;
                {
                    int adapter_request = 0;
                    CTL_LOCK(&bta_shared);
                    adapter_request = bta_shared.req_adapter;
                    CTL_UNLOCK(&bta_shared);
                    if (adapter_request) break;
                }
                if (s_rest_resume && (s_rest_wake || woke_up())) {
                    s_rest_resume = s_rest_wake = 0;
                    note_event("Console woke up, reconnecting the headset");
                    if (ini.ok) {
                        memset(&s_pending_cmd, 0, sizeof s_pending_cmd);
                        s_pending_cmd.kind = CMD_RECONNECT;
                        s_user_connect = 1;
                        break;
                    }
                }
                if (woke_up()) {
                    note_event("Console woke up, looking for the headset");
                    idle_t0 = now_ms();
                    window = BTA_RESUME_PAGE_WINDOW_MS;
                    next_auto = now_ms() + 1500;
                    auto_ok = 1;
                    s_bg_page_count = 0;
                }
                listen_window_tick(&ini);
                CTL_LOCK(&bta_shared);
                connect_requested = bta_shared.req_connect;
                bta_shared.req_connect = 0;
                bta_shared.req_disconnect = 0;
                if (connect_requested) bta_shared.paused = 0;
                CTL_UNLOCK(&bta_shared);
                if (connect_requested && !s_pending_cmd.kind) {
                    (void)poll_cmd(&s_pending_cmd, &ini);
                    if (!s_pending_cmd.kind) s_hold_count = 0;
                }
                if (!connect_requested && poll_cmd(&s_pending_cmd, &ini)) connect_requested = 1;
                if (connect_requested) {
                    CTL_LOCK(&bta_shared);
                    bta_shared.paused = 0;
                    CTL_UNLOCK(&bta_shared);
                    s_user_connect = 1;
                    if (s_pending_cmd.kind != CMD_SCAN) s_bg_page_count = 0;
                    break;
                }
                {
                    int reset = 0;
                    CTL_LOCK(&bta_shared);
                    reset = bta_shared.req_reset;
                    if (reset) bta_shared.req_reset = 0;
                    CTL_UNLOCK(&bta_shared);
                    if (reset && ini.ok) {
                        unsigned handle = acl_track_handle(ini.addr);
                        btlink *link = btlink_create(hci, 1021, 7);
                        if (hci.ops && hci.ops->cmd)
                            hci.ops->cmd(hci.ctx, 0x0402, NULL, 0);
                        if (link) {
                            if (hci.ops && hci.ops->cmd)
                                hci.ops->cmd(hci.ctx, 0x0408, ini.addr, 6);
                            if (handle) btlink_drop_handle(link, handle, 800);
                            btlink_destroy(link);
                        }
                        note_event("Connection reset");
                    }
                }
                persist_gain_if_dirty();
                if (s_paired_count || ini.ok) {
                    btlink *ready_link = NULL;
                    unsigned ready_psm = 0;
                    if (answer_saved_calls(hci, &ini, &ready_link, &ready_psm) ||
                        listen_any_saved(hci, &ini, &ready_link, &ready_psm, 400)) {
                        s_ready_link = ready_link;
                        s_ready_link_psm = ready_psm;
                        break;
                    }
                    (void)woke_up();
                } else {
                    idle_pump(hci, 100);
                }
                CTL_LOCK(&bta_shared);
                paused = bta_shared.paused;
                CTL_UNLOCK(&bta_shared);
                if (auto_ok && !paused && ini.ok && !held(ini.addr) && !cmd_waiting() &&
                    bta_auto_page_ok(s_bg_page_count) &&
                    now_ms() >= next_auto && now_ms() - idle_t0 < window) {
                    btlink *ready_link = NULL;
                    unsigned ready_psm = 0;
                    int reconnected;
                    s_user_connect = 0;
                    btlink_page_scan_hold(hci, 0);
                    s_bg_paging = 1;
                    reconnected = try_saved(hci, &ini, &ready_link, &ready_psm, BTA_PAGE_MS);
                    s_bg_paging = 0;
                    (void)woke_up();
                    s_bg_page_count++;
                    if (reconnected) {
                        note_event("%s turned on, connecting", ini.name[0] ? ini.name : "Headset");
                        s_ready_link = ready_link;
                        s_ready_link_psm = ready_psm;
                        break;
                    }
                    if (bta_stop_requested() || transport_dead(hci)) break;
                    btlink_page_scan_hold(hci, 1);
                    set_why("");
                    write_status("disconnected");
                    ctl_set_state("disconnected", NULL);
                    next_auto = now_ms() + bta_auto_gap_ms(s_bg_page_count);
                }
            }
        }
        listen_window_end();
        if (!transport_dead(hci)) btlink_page_scan_hold(hci, 0);
        if (bta_stop_requested()) break;
        (void)headset_ini_load(&ini);
        continue;
    }

    if (a2dp) a2dp_close(a2dp);
close_hci:
    if (hci.ops) {
        hci_scan_release(hci);
        btlink_release(hci);
    }
    if (hci.ops && hci.ops->close) hci.ops->close(hci.ctx);
out:
    if (failed) bt_failed_wait(failed);
    if (s_rest_thread_started) {
        s_rest_quit = 1;
        pthread_join(s_rest_thread, NULL);
    }
    persist_gain_if_dirty();
    write_status("stopped");
    ctl_set_state("stopped", NULL);
}

