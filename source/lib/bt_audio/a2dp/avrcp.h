/* Bluetooth audio for AniketosHEN.
 * Ported from HearBridge-PS5 (https://github.com/X-F1REBALL-X/HearBridge-PS5),
 * Copyright (C) 2026 X-F1REBALL-X, licensed under GPL-3.0-or-later. */
#ifndef BT_AUDIO_AVRCP_H
#define BT_AUDIO_AVRCP_H

typedef struct {
    int volume;
    int notify_label;
    int our_label;
    int ct_registered;
    int remote_abs;
    int changed;
    int need_register;
    int sink_renders;
    int battery;
    int batt_label;
    int batt_tried;
    int need_batt;
    int vol_from_headset;
    unsigned long rx_cmds, rx_rsps;
    unsigned long vol_reports;
    int vol_refused;
    long now_ms;
    long our_set_ms;
    int seek_vol;
    int key_pending;
    int hold_vol;
} avrcp_state;

const char *avrcp_key_name(int key);

enum {
    AVRCP_BATT_NORMAL = 0,
    AVRCP_BATT_WARNING = 1,
    AVRCP_BATT_CRITICAL = 2,
    AVRCP_BATT_EXTERNAL = 3,
    AVRCP_BATT_FULL = 4
};

const char *avrcp_battery_key(int status);
int avrcp_battery_level(int status);
int avrcp_build_register_battery(avrcp_state *a, unsigned char *out, int max);

#define AVRCP_ECHO_MS 1000
#define AVRCP_HOLD_MS 1500
#define AVRCP_KEY_SEND_MS 150

void avrcp_init(avrcp_state *a, int volume);
int avrcp_reported(const avrcp_state *a);

int avrcp_input(avrcp_state *a, const unsigned char *in, int len,
                unsigned char *out, int max);
int avrcp_build_register_volume(avrcp_state *a, unsigned char *out, int max);
int avrcp_build_set_volume(avrcp_state *a, int vol, unsigned char *out, int max);
int avrcp_key_due(avrcp_state *a);
int avrcp_build_volume_changed(avrcp_state *a, unsigned char *out, int max);

#endif
