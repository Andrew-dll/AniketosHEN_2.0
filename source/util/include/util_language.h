/* Copyright (C) 2025 OnionHEN / LightningMods */

#pragma once

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

bool util_refresh_system_language(void);
int util_cached_system_language(void);
void util_store_system_language(int language);
void util_apply_ui_language(int ui_language);

#ifdef __cplusplus
}
#endif
