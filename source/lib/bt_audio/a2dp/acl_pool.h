/* Bluetooth audio for AniketosHEN.
 * Ported from HearBridge-PS5 (https://github.com/X-F1REBALL-X/HearBridge-PS5),
 * Copyright (C) 2026 X-F1REBALL-X, licensed under GPL-3.0-or-later. */
#ifndef BTA_ACL_POOL_H
#define BTA_ACL_POOL_H

#define FB_IDLE_MS       120
#define FB_IDLE_SEEN_MS  400
#define FB_STEP_MS       10
#define FB_IDLE_MIN_MS   60
#define PACE_TARGET_PKTS 3
#define PACE_CATCHUP_MS  60

typedef struct {
    int limit, outstanding;
    long last_credit_ms, last_fb_ms, last_stats_ms;
    unsigned long sent, queued, dropped, cred_evt, cred_fb, max_q, media_dropped;
    long gap_avg;
    unsigned long stalls;
    long longest_gap;
} acl_pool;

long acl_pool_idle_limit(const acl_pool *p);
void acl_pool_credit(acl_pool *p, int n, int from_event, long now);
void acl_pool_fallback(acl_pool *p, long now);
void acl_pool_sent(acl_pool *p, long now);
int acl_pool_disconnected(acl_pool *p, long now);
long acl_pace_next(long *clock, long dur_ms, long now);
long acl_pace_due(long *clock, long dur_ms, long now, int backlog);

#endif
