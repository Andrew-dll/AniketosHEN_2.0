/* Bluetooth audio for AniketosHEN.
 * Ported from HearBridge-PS5 (https://github.com/X-F1REBALL-X/HearBridge-PS5),
 * Copyright (C) 2026 X-F1REBALL-X, licensed under GPL-3.0-or-later. */
#include "blocklist.h"

#include <pthread.h>
#include <stdio.h>
#include <string.h>

enum {
    BLOCK_KIND_MANUAL = 0,
    BLOCK_KIND_AUTO = 1,
    BLOCK_KIND_ALLOW = 2
};

static pthread_mutex_t s_mutex = PTHREAD_MUTEX_INITIALIZER;
static unsigned char s_addr[BTA_BLOCK_MAX][6];
static unsigned char s_kind[BTA_BLOCK_MAX];
static int s_count;
static const char *const k_kind_names[] = { "manual", "auto", "allow" };
static char s_path[128] = BTA_BLOCK_PATH;

static int hex_value(int c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'F') c += 'a' - 'A';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

int bta_block_parse(const char *s, unsigned char out[6])
{
    int i;
    int hi;
    int lo;

    if (!s || !out) return 0;
    while (*s == ' ' || *s == '\t') s++;
    for (i = 0; i < 6; i++) {
        hi = hex_value((unsigned char)s[0]);
        lo = hi < 0 ? -1 : hex_value((unsigned char)s[1]);
        if (lo < 0) return 0;
        out[i] = (unsigned char)((hi << 4) | lo);
        s += 2;
        if (i < 5) {
            if (*s != ':' && *s != '-') return 0;
            s++;
        }
    }
    return *s == '\0' || *s == '\r' || *s == '\n' || *s == ' ' || *s == '&';
}

static int find_index(const unsigned char addr[6])
{
    int i;

    for (i = 0; i < s_count; i++)
        if (memcmp(s_addr[i], addr, 6) == 0) return i;
    return -1;
}

static int save_locked(void)
{
    char tmp[140];
    FILE *f;
    int i;
    int failed = 0;

    snprintf(tmp, sizeof tmp, "%s.tmp", s_path);
    f = fopen(tmp, "w");
    if (!f) return 0;
    for (i = 0; i < s_count; i++) {
        if (fprintf(f, "%02X:%02X:%02X:%02X:%02X:%02X %s\n",
                    s_addr[i][0], s_addr[i][1], s_addr[i][2],
                    s_addr[i][3], s_addr[i][4], s_addr[i][5],
                    k_kind_names[s_kind[i]]) < 0)
            failed = 1;
    }
    if (fclose(f) != 0) failed = 1;
    if (failed || rename(tmp, s_path) != 0) {
        remove(tmp);
        return 0;
    }
    return 1;
}

int bta_block_load(const char *path)
{
    FILE *f;
    char line[64];
    unsigned char addr[6];
    int count;

    pthread_mutex_lock(&s_mutex);
    if (path) snprintf(s_path, sizeof s_path, "%s", path);
    s_count = 0;
    f = fopen(s_path, "r");
    if (f) {
        while (s_count < BTA_BLOCK_MAX && fgets(line, sizeof line, f)) {
            if (!bta_block_parse(line, addr) || find_index(addr) >= 0)
                continue;
            if (strstr(line, " allow"))
                s_kind[s_count] = BLOCK_KIND_ALLOW;
            else if (strstr(line, " auto"))
                s_kind[s_count] = BLOCK_KIND_AUTO;
            else
                s_kind[s_count] = BLOCK_KIND_MANUAL;
            memcpy(s_addr[s_count], addr, 6);
            s_count++;
        }
        fclose(f);
    }
    count = s_count;
    pthread_mutex_unlock(&s_mutex);
    return count;
}

int bta_block_has(const unsigned char addr[6])
{
    int index;
    int blocked;

    if (!addr) return 0;
    pthread_mutex_lock(&s_mutex);
    index = find_index(addr);
    blocked = index >= 0 && s_kind[index] != BLOCK_KIND_ALLOW;
    pthread_mutex_unlock(&s_mutex);
    return blocked;
}

static int add_locked(const unsigned char addr[6], int kind)
{
    int index = find_index(addr);
    unsigned char previous_kind;

    if (index >= 0) {
        if (kind == BLOCK_KIND_AUTO) return 0;
        if (s_kind[index] == kind) return 1;
        previous_kind = s_kind[index];
        s_kind[index] = (unsigned char)kind;
        if (save_locked()) return 1;
        s_kind[index] = previous_kind;
        return 0;
    }
    if (s_count >= BTA_BLOCK_MAX) return 0;
    memcpy(s_addr[s_count], addr, 6);
    s_kind[s_count] = (unsigned char)kind;
    s_count++;
    if (save_locked()) return 1;
    s_count--;
    return 0;
}

int bta_block_add(const unsigned char addr[6])
{
    int ok;

    if (!addr) return 0;
    pthread_mutex_lock(&s_mutex);
    ok = add_locked(addr, BLOCK_KIND_MANUAL);
    pthread_mutex_unlock(&s_mutex);
    return ok;
}

int bta_block_remove(const unsigned char addr[6])
{
    unsigned char saved_addr[6];
    unsigned char saved_kind;
    int index;
    int ok = 1;

    if (!addr) return 0;
    pthread_mutex_lock(&s_mutex);
    index = find_index(addr);
    if (index >= 0 && s_kind[index] == BLOCK_KIND_AUTO) {
        s_kind[index] = BLOCK_KIND_ALLOW;
        if (!save_locked()) {
            s_kind[index] = BLOCK_KIND_AUTO;
            ok = 0;
        }
    } else if (index >= 0) {
        memcpy(saved_addr, s_addr[index], 6);
        saved_kind = s_kind[index];
        memmove(s_addr[index], s_addr[index + 1],
                (size_t)(s_count - index - 1) * 6);
        memmove(s_kind + index, s_kind + index + 1,
                (size_t)(s_count - index - 1));
        s_count--;
        if (!save_locked()) {
            memmove(s_addr[index + 1], s_addr[index],
                    (size_t)(s_count - index) * 6);
            memmove(s_kind + index + 1, s_kind + index,
                    (size_t)(s_count - index));
            memcpy(s_addr[index], saved_addr, 6);
            s_kind[index] = saved_kind;
            s_count++;
            ok = 0;
        }
    }
    pthread_mutex_unlock(&s_mutex);
    return ok;
}

int bta_block_json(char *out, int cap)
{
    int i;
    int len;
    int written = 0;
    int failed = 0;

    if (!out || cap < 64) return -1;
    pthread_mutex_lock(&s_mutex);
    len = snprintf(out, (size_t)cap, "{\"blocked\":[");
    for (i = 0; i < s_count; i++) {
        int n;
        if (s_kind[i] == BLOCK_KIND_ALLOW) continue;
        n = snprintf(out + len, (size_t)(cap - len),
                     "%s{\"addr\":\"%02X:%02X:%02X:%02X:%02X:%02X\",\"auto\":%d}",
                     written++ ? "," : "",
                     s_addr[i][0], s_addr[i][1], s_addr[i][2],
                     s_addr[i][3], s_addr[i][4], s_addr[i][5],
                     s_kind[i] == BLOCK_KIND_AUTO);
        if (n < 0 || n >= cap - len) {
            failed = 1;
            break;
        }
        len += n;
    }
    pthread_mutex_unlock(&s_mutex);
    if (failed || cap - len < 3) return -1;
    len += snprintf(out + len, (size_t)(cap - len), "]}");
    return len;
}

int bta_block_is_controller(unsigned cod, const char *name)
{
    unsigned major = (cod >> 8) & 0x1F;
    unsigned minor = (cod >> 2) & 0x3F;

    if (major == 0x05 && ((minor & 0x0F) == 0x01 || (minor & 0x0F) == 0x02))
        return 1;
    if (name && (strstr(name, "Wireless Controller") || strstr(name, "DualSense") ||
                 strstr(name, "DUALSHOCK")))
        return 1;
    return 0;
}

int bta_block_auto(const unsigned char addr[6], unsigned cod, const char *name)
{
    int added;

    if (!addr || !bta_block_is_controller(cod, name)) return 0;
    pthread_mutex_lock(&s_mutex);
    added = add_locked(addr, BLOCK_KIND_AUTO);
    pthread_mutex_unlock(&s_mutex);
    return added;
}
