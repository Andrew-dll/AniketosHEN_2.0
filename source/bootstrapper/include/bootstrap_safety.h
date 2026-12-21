/* Copyright (C) 2026 OnionHEN / LightningMods */
#pragma once

#include <aniketos/boot_safety.h>

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

bool bootstrap_safety_lock(void);
bool bootstrap_kstuff_too_new(uint32_t firmware_version);
aniketos_boot_level bootstrap_safety_begin(const char *firmware_text);
void bootstrap_step(const char *format, ...)
    __attribute__((format(printf, 1, 2)));
void bootstrap_report(const char *kind, const char *body);
void bootstrap_safety_notice(const char *text);
void bootstrap_safety_flush(bool icon_ready);

#ifdef __cplusplus
}
#endif
