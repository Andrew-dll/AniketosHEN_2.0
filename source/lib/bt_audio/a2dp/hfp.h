/* Bluetooth audio for AniketosHEN.
 * Ported from HearBridge-PS5 (https://github.com/X-F1REBALL-X/HearBridge-PS5),
 * Copyright (C) 2026 X-F1REBALL-X, licensed under GPL-3.0-or-later. */
#ifndef BT_AUDIO_HFP_H
#define BT_AUDIO_HFP_H

#define HFP_RFCOMM_CHANNEL 1
#define HFP_AG_FEATURES    0x0400

#define RFC_SABM 0x2F
#define RFC_UA   0x63
#define RFC_DM   0x0F
#define RFC_DISC 0x43
#define RFC_UIH  0xEF
#define RFC_PF   0x10

typedef void (*hfp_send_fn)(void *ud, const unsigned char *p, int n);
typedef void (*hfp_log_fn)(const char *msg);

typedef struct {
    int dlci;
    int cr;
    int type;
    int pf;
    int credits;
    const unsigned char *info;
    int len;
} rfc_frame;

typedef struct {
    hfp_send_fn send;
    void *ud;
    hfp_log_fn log;
    int mux_up;
    int peer_init;
    int dlci;
    int dlci_up;
    int cfc;
    int tx_credits;
    int rx_credits;
    int mtu;
    unsigned char outq[512];
    int outq_n;
    char line[160];
    int line_n;
    int hf_features;
    int slc;
    int bind_batt;
    int battery;
    int battery_seq;
    int battery_src;
    int closing;
} hfp_state;

void hfp_init(hfp_state *h, hfp_send_fn send, void *ud, hfp_log_fn log);
void hfp_input(hfp_state *h, const unsigned char *d, int len);
int hfp_close(hfp_state *h);
int hfp_closed(const hfp_state *h);

unsigned char rfc_fcs(const unsigned char *p, int n);
int rfc_build(unsigned char *out, int max, int dlci, int cr, int type, int pf,
              int credits, const unsigned char *info, int len);
int rfc_parse(const unsigned char *d, int len, int cfc, rfc_frame *f);

int hfp_at(hfp_state *h, const char *in, char *out, int max);

#endif
