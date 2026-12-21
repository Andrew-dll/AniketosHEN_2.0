/* Bluetooth audio for AniketosHEN.
 * Ported from HearBridge-PS5 (https://github.com/X-F1REBALL-X/HearBridge-PS5),
 * Copyright (C) 2026 X-F1REBALL-X, licensed under GPL-3.0-or-later. */
#ifndef BT_AUDIO_ALERTS_H
#define BT_AUDIO_ALERTS_H

#define BTA_BATT_WARN1 20
#define BTA_BATT_WARN2 10

typedef struct {
    int fired;
} bta_batt_alert;

void bta_batt_alert_reset(bta_batt_alert *a);
int bta_batt_alert_step(bta_batt_alert *a, int level, int charging);

#endif
