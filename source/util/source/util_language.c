/* Copyright (C) 2025 OnionHEN / LightningMods */

#include "util_language.h"
#include <aniketos/notify_i18n.h>

#include <stdatomic.h>

extern int sceSystemServiceParamGetInt(int param_id, int *value);

enum {
  kLanguageParamId = 1,
  kDefaultLanguage = 1,
};

static atomic_int g_system_language = ATOMIC_VAR_INIT(kDefaultLanguage);

void util_store_system_language(int language) {
  atomic_store_explicit(&g_system_language, language, memory_order_relaxed);
}

bool util_refresh_system_language(void) {
  int language = kDefaultLanguage;
  const int result = sceSystemServiceParamGetInt(kLanguageParamId, &language);
  if (result < 0 || language < 0) {
    return false;
  }

  util_store_system_language(language);
  return true;
}

int util_cached_system_language(void) {
  return atomic_load_explicit(&g_system_language, memory_order_relaxed);
}

void util_apply_ui_language(int ui_language) {
  aniketos_notify_apply_ui_language(ui_language, util_cached_system_language());
}
