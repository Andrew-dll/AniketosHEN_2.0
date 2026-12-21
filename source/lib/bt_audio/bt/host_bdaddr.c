/* Bluetooth audio for AniketosHEN.
 * Ported from HearBridge-PS5 (https://github.com/X-F1REBALL-X/HearBridge-PS5),
 * Copyright (C) 2026 X-F1REBALL-X, licensed under GPL-3.0-or-later. */
#include "host_bdaddr.h"

#include <stdio.h>
#include <string.h>

#include "hci_cmd.h"
#include "realtek_fw.h"

static int hex_value(char c)
{
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    if (c >= 'A' && c <= 'F')
        return c - 'A' + 10;
    return -1;
}

static int parse_addr_line(const char *line, unsigned char out[6])
{
    unsigned char addr[6];
    int i;

    if (!line || !out)
        return 0;
    for (i = 0; i < 6; i++) {
        int hi = hex_value(line[0]);
        int lo;

        if (hi < 0)
            return 0;
        lo = hex_value(line[1]);
        if (lo < 0)
            return 0;
        addr[5 - i] = (unsigned char)((hi << 4) | lo);
        line += 2;
        if (i < 5) {
            if (*line != ':')
                return 0;
            line++;
        }
    }
    if (*line != '\0')
        return 0;
    memcpy(out, addr, sizeof addr);
    return 1;
}

int bta_host_bdaddr_load(unsigned char out[6])
{
    FILE *f;
    char line[64];
    size_t len;

    if (!out)
        return 0;
    f = fopen(BTA_HOST_BDADDR_PATH, "r");
    if (!f)
        return 0;
    if (!fgets(line, sizeof line, f)) {
        fclose(f);
        return 0;
    }
    fclose(f);
    len = strlen(line);
    while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r'))
        line[--len] = 0;
    return parse_addr_line(line, out);
}

int bta_host_bdaddr_save(const unsigned char addr[6])
{
    FILE *f;
    char astr[18];

    if (!addr)
        return 0;
    hci_addr_str(addr, astr);
    f = fopen(BTA_HOST_BDADDR_PATH, "w");
    if (!f)
        return 0;
    if (fprintf(f, "%s\n", astr) < 0) {
        fclose(f);
        return 0;
    }
    return fclose(f) == 0;
}

static int read_bd_addr(hci_t hci, unsigned char out[6])
{
    unsigned char cc[32];
    int cc_len = 0;

    if (!hci_cmd_sync(hci, BTA_OP_READ_BD_ADDR, NULL, 0, cc, &cc_len, (int)sizeof cc)
        || cc_len < 12 || cc[5] != 0)
        return 0;
    memcpy(out, cc + 6, 6);
    return 1;
}

static int same_addr(const unsigned char a[6], const unsigned char b[6])
{
    return memcmp(a, b, 6) == 0;
}

#define BTA_OP_CSR_BCCMD 0xfc00

static int csr_vendor(hci_t hci, const unsigned char *body, int body_len,
                      unsigned char *rp, int *rp_len, int rp_max)
{
    unsigned char cp[64];
    int n = 0;

    if (body_len < 0 || body_len > 60)
        return 0;
    cp[0] = 0xc2;
    memcpy(cp + 1, body, (size_t)body_len);
    if (!hci_cmd_vendor(hci, BTA_OP_CSR_BCCMD, cp, body_len + 1, rp, &n, rp_max))
        return 0;
    *rp_len = n;
    if (n == 0)
        return 1;
    return rp[0] == 0xc2;
}

static int csr_write_bdaddr(hci_t hci, const unsigned char addr[6])
{
    unsigned char cmd[] = {
        0x02, 0x00, 0x0c, 0x00, 0x11, 0x47, 0x03, 0x70,
        0x00, 0x00, 0x01, 0x00, 0x04, 0x00, 0x00, 0x00,
        addr[2], 0x00, addr[0], addr[1], addr[3], 0x00, addr[4], addr[5]
    };
    unsigned char rp[64];
    int rp_len = 0;

    if (!csr_vendor(hci, cmd, (int)sizeof cmd, rp, &rp_len, (int)sizeof rp))
        return 0;
    if (rp_len >= 11 && (rp[9] | (rp[10] << 8)) != 0)
        return 0;
    return 1;
}

void bta_host_bdaddr_learn_console(hci_t hci)
{
    unsigned char cur[6], saved[6];

    if (!read_bd_addr(hci, cur))
        return;
    if (bta_host_bdaddr_load(saved) && same_addr(saved, cur))
        return;
    (void)bta_host_bdaddr_save(cur);
}

int bta_host_bdaddr_sync_usb(hci_t hci, int is_csr, int is_realtek)
{
    unsigned char want[6], cur[6];
    int have_want;

    have_want = bta_host_bdaddr_load(want);
    if (!read_bd_addr(hci, cur))
        return 1;

    if (!have_want) {
        (void)bta_host_bdaddr_save(cur);
        return 1;
    }

    if (same_addr(cur, want))
        return 1;

    if (is_csr) {
        (void)csr_write_bdaddr(hci, want);
    } else if (is_realtek) {
        bta_rtl_bdaddr_override(want);
        (void)bta_rtl_repatch_bdaddr(hci, want);
        bta_rtl_bdaddr_override(NULL);
    } else {
        return 1;
    }

    (void)read_bd_addr(hci, cur);
    return 1;
}
