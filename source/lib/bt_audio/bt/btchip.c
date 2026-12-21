/* Bluetooth audio for AniketosHEN.
 * Ported from HearBridge-PS5 (https://github.com/X-F1REBALL-X/HearBridge-PS5),
 * Copyright (C) 2026 X-F1REBALL-X, licensed under GPL-3.0-or-later. */
#include "btchip.h"

#include <stdio.h>
#include <string.h>

const char *btchip_vendor(int vid)
{
    switch (vid) {
    case BTCHIP_VID_MARVELL:  return "Marvell/NXP";
    case BTCHIP_VID_MEDIATEK: return "MediaTek";
    case BTCHIP_VID_REALTEK:  return "Realtek";
    case BTCHIP_VID_CSR:      return "CSR";
    case BTCHIP_VID_BROADCOM: return "Broadcom";
    case BTCHIP_VID_INTEL:    return "Intel";
    default:                  return NULL;
    }
}

int btchip_is_mediatek(int vid)
{
    return vid == BTCHIP_VID_MEDIATEK;
}

int btchip_is_realtek(int vid)
{
    return vid == BTCHIP_VID_REALTEK;
}

int btchip_is_csr(int vid)
{
    return vid == BTCHIP_VID_CSR;
}

void btchip_describe(int vid, int pid, char *out, int cap)
{
    const char *vendor;

    if (!out || cap <= 0) return;
    if (vid < 0 || vid > 0xffff || pid < 0 || pid > 0xffff) {
        out[0] = 0;
        return;
    }
    vendor = btchip_vendor(vid);
    if (vid == BTCHIP_VID_CSR && pid == 0x0001)
        snprintf(out, (size_t)cap, "CSR8510 (%04x:%04x)", vid, pid);
    else if (vendor)
        snprintf(out, (size_t)cap, "%s (%04x:%04x)", vendor, vid, pid);
    else
        snprintf(out, (size_t)cap, "%04x:%04x", vid, pid);
}

static int is_blank(char c)
{
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

static char lower(char c)
{
    return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
}

int btchip_parse_override(const char *text)
{
    char word[16];
    int len = 0;

    if (!text) return -1;
    while (*text && is_blank(*text)) text++;
    while (*text && !is_blank(*text) && len < (int)sizeof word - 1)
        word[len++] = lower(*text++);
    word[len] = 0;
    if (!strcmp(word, "mediatek") || !strcmp(word, "mtk"))
        return BTCHIP_PROFILE_MEDIATEK;
    if (!strcmp(word, "marvell") || !strcmp(word, "nxp") || !strcmp(word, "default"))
        return BTCHIP_PROFILE_DEFAULT;
    return -1;
}

int btchip_profile(int vid, int override)
{
    if (override == BTCHIP_PROFILE_DEFAULT || override == BTCHIP_PROFILE_MEDIATEK)
        return override;
    return btchip_is_mediatek(vid) ? BTCHIP_PROFILE_MEDIATEK : BTCHIP_PROFILE_DEFAULT;
}

const char *btchip_profile_name(int profile)
{
    return profile == BTCHIP_PROFILE_MEDIATEK ? "mediatek" : "default";
}

static int s_override = -1;

void btchip_set_override(int override)
{
    s_override = (override == BTCHIP_PROFILE_DEFAULT || override == BTCHIP_PROFILE_MEDIATEK)
        ? override : -1;
}

int btchip_get_override(void)
{
    return s_override;
}
