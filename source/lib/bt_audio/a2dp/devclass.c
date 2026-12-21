/* Bluetooth audio for AniketosHEN.
 * Ported from HearBridge-PS5 (https://github.com/X-F1REBALL-X/HearBridge-PS5),
 * Copyright (C) 2026 X-F1REBALL-X, licensed under GPL-3.0-or-later. */
#include "devclass.h"

#include <string.h>

static int says_tv(const char *name)
{
    for (; name && name[0] && name[1]; name++)
        if ((name[0] | 0x20) == 't' && (name[1] | 0x20) == 'v' &&
            !((name[2] | 0x20) >= 'a' && (name[2] | 0x20) <= 'z'))
            return 1;
    return 0;
}

static int has(const char *haystack, const char *needle)
{
    size_t i, k;

    if (!haystack)
        return 0;
    for (i = 0; haystack[i]; i++) {
        for (k = 0; needle[k]; k++) {
            char c = haystack[i + k];
            if (!c || (c | 0x20) != (needle[k] | 0x20))
                break;
        }
        if (!needle[k])
            return 1;
    }
    return 0;
}

int bta_dev_name_hints_headphones(const char *name)
{
    static const char *const hints[] = {
        "buds", "wf-", "wh-", "airpods", "pods",
        "ear", "head", "freeclip", "freebuds",
        "speaker", "soundbar", "soundcore",
        "home mini", "nest mini", "google home", "momentum"
    };
    unsigned i;

    for (i = 0; i < sizeof hints / sizeof *hints; i++)
        if (has(name, hints[i]))
            return 1;
    return 0;
}

static int dev_rank(uint32_t cod, const char *name)
{
    unsigned major = (cod >> 8) & 0x1F;
    unsigned minor = (cod >> 2) & 0x3F;

    if (!name)
        name = "";

    if (major == 4) {
        switch (minor) {
        case 0x06:
        case 0x01: return 0;
        case 0x07:
        case 0x05:
        case 0x0A: return 1;
        case 0x02: return 2;
        default: break;
        }
        if (minor == 0x0F && !name[0])
            return 4;
        if (minor == 0x0F && !says_tv(name) &&
            (has(name, "airpods") || has(name, "buds") ||
             has(name, "pods") || has(name, "freeclip")))
            return 3;
        if (minor == 0x08 || minor == 0x09 || minor == 0x0B || minor == 0x0C ||
            minor == 0x0D || minor == 0x0E || minor == 0x0F || minor == 0x10)
            return -1;
    }
    if (major == 1 || major == 2)
        return -1;
    if (major == 5 && ((minor & 0x0F) == 0x01 || (minor & 0x0F) == 0x02))
        return -1;
    if (has(name, "Wireless Controller") || has(name, "DualSense") || has(name, "DUALSHOCK"))
        return -1;
    return bta_dev_name_hints_headphones(name) ? 3 : -1;
}

const char *bta_dev_kind(uint32_t cod, const char *name)
{
    unsigned major = (cod >> 8) & 0x1F;
    unsigned minor = (cod >> 2) & 0x3F;
    int audio_svc = (cod >> 21) & 1;

    if (major != 4)
        return bta_dev_name_hints_headphones(name) ? "headphones" : audio_svc ? "audio" : 0;
    switch (minor) {
    case 0x06: return "headphones";
    case 0x01: return "headset";
    case 0x05: return "speaker";
    case 0x07: return "portable";
    case 0x0A: return "hifi";
    case 0x08: return "car";
    case 0x02: return "handsfree";
    case 0x09:
    case 0x0E:
    case 0x0F: return "tv";
    default: return says_tv(name) ? "tv" : "av";
    }
}

int bta_dev_rank_class(uint32_t cod)
{
    return dev_rank(cod, "");
}

int bta_dev_rank(uint32_t cod, const char *name)
{
    int rank = dev_rank(cod, name);

    if (rank > 1 && (!name || !name[0]))
        return -1;
    return rank;
}
