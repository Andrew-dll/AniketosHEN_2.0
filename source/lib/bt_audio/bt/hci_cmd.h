/* Bluetooth audio for AniketosHEN.
 * Ported from HearBridge-PS5 (https://github.com/X-F1REBALL-X/HearBridge-PS5),
 * Copyright (C) 2026 X-F1REBALL-X, licensed under GPL-3.0-or-later. */
#ifndef BT_AUDIO_HCI_CMD_H
#define BT_AUDIO_HCI_CMD_H

#include "hci.h"

#define BTA_OP_INQUIRY             0x0401
#define BTA_OP_INQUIRY_CANCEL      0x0402
#define BTA_OP_CREATE_CONNECTION   0x0405
#define BTA_OP_DISCONNECT          0x0406
#define BTA_OP_LINK_KEY_REPLY      0x040B
#define BTA_OP_LINK_KEY_NEG_REPLY  0x040C
#define BTA_OP_PIN_CODE_REPLY      0x040D
#define BTA_OP_AUTH_REQUESTED      0x0411
#define BTA_OP_SET_ENCRYPTION      0x0413
#define BTA_OP_REMOTE_NAME_REQ     0x0419
#define BTA_OP_IO_CAP_REPLY        0x042B
#define BTA_OP_USER_CONFIRM_REPLY  0x042C
#define BTA_OP_RESET               0x0C03
#define BTA_OP_SET_EVENT_FILTER    0x0C05
#define BTA_OP_SET_EVENT_MASK      0x0C01
#define BTA_OP_WRITE_LOCAL_NAME    0x0C13
#define BTA_OP_READ_SCAN_ENABLE    0x0C19
#define BTA_OP_WRITE_PAGE_TIMEOUT  0x0C18
#define BTA_OP_WRITE_SCAN_ENABLE   0x0C1A
#define BTA_OP_WRITE_CLASS_OF_DEV  0x0C24
#define BTA_OP_WRITE_INQUIRY_MODE  0x0C45
#define BTA_OP_READ_SSP_MODE       0x0C55
#define BTA_OP_WRITE_SSP_MODE      0x0C56
#define BTA_OP_READ_LOCAL_VERSION  0x1001
#define BTA_OP_READ_LOCAL_FEATURES 0x1003
#define BTA_OP_READ_BUFFER_SIZE    0x1005
#define BTA_OP_READ_BD_ADDR        0x1009

int hci_cmd_sync(hci_t hci, unsigned op, const void *params, int plen,
                 unsigned char *out, int *out_len, int out_max);
int hci_cmd_sync_once(hci_t hci, unsigned op, const void *params, int plen,
                      unsigned char *out, int *out_len, int out_max);
int hci_cmd_status(hci_t hci, unsigned op, const void *params, int plen);
int hci_cmd_vendor(hci_t hci, unsigned op, const void *params, int plen,
                   unsigned char *out, int *out_len, int out_max);
void hci_addr_str(const unsigned char addr[6], char buf[18]);

void hci_scan_pause(hci_t hci, const char *why);
void hci_scan_pause_page(hci_t hci, const char *why);
void hci_scan_pause_enable(int on);
void hci_scan_resume(hci_t hci);
void hci_scan_release(hci_t hci);
void hci_scan_check(hci_t hci);

void hci_set_mediatek(int on);
int  hci_is_mediatek(void);

#endif
