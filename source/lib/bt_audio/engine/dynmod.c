/* Bluetooth audio for AniketosHEN.
 * Ported from HearBridge-PS5 (https://github.com/X-F1REBALL-X/HearBridge-PS5),
 * Copyright (C) 2026 X-F1REBALL-X, licensed under GPL-3.0-or-later. */
#include "dynmod.h"
#include <ps5/kernel.h>

#include <stdio.h>
#include <string.h>

#define NID_LOAD_START_MODULE "wzvqT4UqKX8"

typedef int (*load_start_fn)(const char *, size_t, const void *, uint32_t, void *, int *);
typedef int (*modlist_fn)(uint32_t *list, size_t max, size_t *count);

static const char *const kernel_modules[] = {
    "libkernel_web.sprx",
    "libkernel.sprx",
    "libkernel_sys.sprx"
};

intptr_t bta_mod_sym(uint32_t handle, const char *nid, const char *name)
{
    intptr_t address = 0;
    if (!handle) return 0;
    if (nid) address = kernel_dynlib_resolve(-1, handle, nid);
    if (!address && name) address = kernel_dynlib_dlsym(-1, handle, name);
    return address;
}

intptr_t bta_kernel_sym(const char *nid, const char *name, uint32_t *handle_out)
{
    size_t i;
    for (i = 0; i < sizeof kernel_modules / sizeof kernel_modules[0]; i++) {
        uint32_t handle = 0;
        intptr_t address;
        if (kernel_dynlib_handle(-1, kernel_modules[i], &handle) != 0 || !handle) continue;
        address = bta_mod_sym(handle, nid, name);
        if (address) {
            if (handle_out) *handle_out = handle;
            return address;
        }
    }
    return 0;
}

static void write_how(char *how, int max, const char *text)
{
    if (how && max > 0) snprintf(how, (size_t)max, "%s", text);
}

intptr_t bta_mod_scan(const char *nid, const char *name, uint32_t *handle_out, int *count_out)
{
    static uint32_t list[256];
    modlist_fn get_module_list =
        (modlist_fn)bta_kernel_sym(NULL, "sceKernelGetModuleList", NULL);
    size_t count = 0, i;

    if (count_out) *count_out = -1;
    if (!get_module_list) return 0;
    if (get_module_list(list, sizeof list / sizeof list[0], &count) != 0) return 0;
    if (count > sizeof list / sizeof list[0]) count = sizeof list / sizeof list[0];
    if (count_out) *count_out = (int)count;
    for (i = 0; i < count; i++) {
        intptr_t address = bta_mod_sym(list[i], nid, name);
        if (address) {
            if (handle_out) *handle_out = list[i];
            return address;
        }
    }
    return 0;
}

uint32_t bta_mod_open(const char *basename, char *how, int how_max)
{
    static const char *const roots[] = {
        "/system/common/lib/",
        "/system/priv/lib/",
        "/system_ex/common_ex/lib/",
        "/system_ex/priv_ex/lib/",
        ""
    };
    load_start_fn load_start;
    char path[160], message[128];
    char names[3][80];
    uint32_t handle = 0;
    size_t i;
    int load_result = 0, module_id = 0;

    snprintf(names[0], sizeof names[0], "%s", basename);
    snprintf(names[1], sizeof names[1], "%s", basename);
    {
        char *suffix = strstr(names[1], ".sprx");
        if (suffix) *suffix = '\0';
    }
    snprintf(names[2], sizeof names[2], "%s.native.sprx", names[1]);
    for (i = 0; i < 3; i++) {
        handle = 0;
        if (kernel_dynlib_handle(-1, names[i], &handle) == 0 && handle) {
            snprintf(message, sizeof message, "found by name %s, handle %#x", names[i], handle);
            write_how(how, how_max, message);
            return handle;
        }
    }

    load_start = (load_start_fn)bta_kernel_sym(NID_LOAD_START_MODULE, "sceKernelLoadStartModule", NULL);
    if (!load_start) {
        write_how(how, how_max, "not found by name, no sceKernelLoadStartModule");
        return 0;
    }
    for (i = 0; i < sizeof roots / sizeof roots[0]; i++) {
        snprintf(path, sizeof path, "%s%s", roots[i], basename);
        module_id = 0;
        load_result = load_start(path, 0, NULL, 0, NULL, &module_id);
        handle = 0;
        if (kernel_dynlib_handle(-1, basename, &handle) == 0 && handle) {
            snprintf(message, sizeof message, "loaded from %s, handle %#x", path, handle);
            break;
        }
        if (load_result > 0) {
            handle = (uint32_t)load_result;
            snprintf(message, sizeof message, "loaded from %s, handle %#x (module id)", path, handle);
            break;
        }
    }
    if (!handle) {
        snprintf(message, sizeof message, "not found (last rv %#x res %#x)",
                 (unsigned)load_result, (unsigned)module_id);
    }
    write_how(how, how_max, message);
    return handle;
}
