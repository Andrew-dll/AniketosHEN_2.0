/* Bluetooth audio for AniketosHEN.
 * Ported from HearBridge-PS5 (https://github.com/X-F1REBALL-X/HearBridge-PS5),
 * Copyright (C) 2026 X-F1REBALL-X, licensed under GPL-3.0-or-later. */
#include "diag.h"

#include <errno.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

struct diag_entry {
    char key[DIAG_KEY_MAX];
    char val[DIAG_VAL_MAX];
};

static pthread_mutex_t diag_mu = PTHREAD_MUTEX_INITIALIZER;
static struct diag_entry entries[DIAG_MAX_ENTRIES];
static int entry_count;
static char save_path[128];

static void set_path_locked(const char *path)
{
    if (!path || snprintf(save_path, sizeof save_path, "%s", path) >= (int)sizeof save_path)
        save_path[0] = 0;
}

void diag_init(const char *path)
{
    pthread_mutex_lock(&diag_mu);
    memset(entries, 0, sizeof entries);
    entry_count = 0;
    set_path_locked(path);
    pthread_mutex_unlock(&diag_mu);
}

void diag_set_path(const char *path)
{
    pthread_mutex_lock(&diag_mu);
    set_path_locked(path);
    pthread_mutex_unlock(&diag_mu);
}

void diag_set(const char *key, const char *fmt, ...)
{
    char val[DIAG_VAL_MAX];
    va_list ap;
    char *p;
    int i;

    if (!key || !key[0]) return;
    va_start(ap, fmt);
    (void)vsnprintf(val, sizeof val, fmt, ap);
    va_end(ap);
    for (p = val; *p; p++)
        if (*p == '\n' || *p == '\r') *p = ' ';

    pthread_mutex_lock(&diag_mu);
    for (i = 0; i < entry_count; i++)
        if (!strncmp(entries[i].key, key, DIAG_KEY_MAX - 1)) break;
    if (i == entry_count) {
        if (entry_count == DIAG_MAX_ENTRIES) {
            pthread_mutex_unlock(&diag_mu);
            return;
        }
        snprintf(entries[i].key, sizeof entries[i].key, "%s", key);
        entry_count++;
    }
    snprintf(entries[i].val, sizeof entries[i].val, "%s", val);
    pthread_mutex_unlock(&diag_mu);
}

static int render_locked(char *out, size_t cap)
{
    size_t n = 0;
    int i;

    if (!cap) return 0;
    out[0] = 0;
    for (i = 0; i < entry_count; i++) {
        int w = snprintf(out + n, cap - n, "%s: %s\n", entries[i].key, entries[i].val);
        if (w < 0) break;
        if ((size_t)w >= cap - n) {
            n = cap - 1;
            out[n] = 0;
            break;
        }
        n += (size_t)w;
    }
    return (int)n;
}

int diag_text(char *out, size_t cap)
{
    int n;

    pthread_mutex_lock(&diag_mu);
    n = render_locked(out, cap);
    pthread_mutex_unlock(&diag_mu);
    return n;
}

int diag_save(void)
{
    static char buf[DIAG_MAX_ENTRIES * (DIAG_KEY_MAX + DIAG_VAL_MAX + 3)];
    char path[128], tmp_path[140];
    FILE *f;
    int n, err = 0;

    pthread_mutex_lock(&diag_mu);
    snprintf(path, sizeof path, "%s", save_path);
    if (!path[0]) {
        pthread_mutex_unlock(&diag_mu);
        errno = EINVAL;
        return -1;
    }
    n = render_locked(buf, sizeof buf);
    snprintf(tmp_path, sizeof tmp_path, "%s.tmp", path);
    f = fopen(tmp_path, "w");
    if (!f) {
        err = errno ? errno : EIO;
    } else {
        if (fwrite(buf, 1, (size_t)n, f) != (size_t)n)
            err = errno ? errno : EIO;
        if (fclose(f) != 0 && !err)
            err = errno ? errno : EIO;
        if (!err && rename(tmp_path, path) != 0)
            err = errno ? errno : EIO;
        if (err)
            remove(tmp_path);
    }
    pthread_mutex_unlock(&diag_mu);
    if (err) {
        errno = err;
        return -1;
    }
    return 0;
}
