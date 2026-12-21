/* Copyright (C) 2025 OnionHEN / LightningMods */

#pragma once

#ifdef __cplusplus
extern "C" {
#endif

typedef enum aniketos_notify_language {
  ANIKETOS_NOTIFY_LANG_ZH_HANS = 0,
  ANIKETOS_NOTIFY_LANG_EN = 1,
  ANIKETOS_NOTIFY_LANG_AR = 2,
  ANIKETOS_NOTIFY_LANG_ZH_HANT = 3,
  ANIKETOS_NOTIFY_LANG_JA = 4,
  ANIKETOS_NOTIFY_LANG_FR = 5,
  ANIKETOS_NOTIFY_LANG_DE = 6,
  ANIKETOS_NOTIFY_LANG_KO = 7,
  ANIKETOS_NOTIFY_LANG_ES = 8,
  ANIKETOS_NOTIFY_LANG_PT_BR = 9,
  ANIKETOS_NOTIFY_LANG_IT = 10,
  ANIKETOS_NOTIFY_LANG_RU = 11,
  ANIKETOS_NOTIFY_LANG_PL = 12,
  ANIKETOS_NOTIFY_LANG_TH = 13,
} aniketos_notify_language_t;

void aniketos_notify_set_language(aniketos_notify_language_t language);
aniketos_notify_language_t aniketos_notify_get_language(void);
aniketos_notify_language_t aniketos_notify_resolve_language(
    int ui_language, int system_language);
void aniketos_notify_apply_ui_language(int ui_language, int system_language);
const char *aniketos_notify_locale_tag(void);
const char *aniketos_notify_tr(const char *key);

#ifdef __cplusplus
}
#endif
