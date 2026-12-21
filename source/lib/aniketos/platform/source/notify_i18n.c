/* Copyright (C) 2025 OnionHEN / LightningMods */

#include <aniketos/notify_i18n.h>

#include <stdatomic.h>
#include <stdint.h>
#include <string.h>

#include "notify_i18n_catalog.inc"

static const char *const kLanguageLocaleTags[] = {
    "zh-CN", "en-US", "ar-SA", "zh-TW", "ja-JP", "fr-FR", "de-DE",
    "ko-KR", "es-ES", "pt-BR", "it-IT", "ru-RU", "pl-PL", "th-TH",
};

static const uint8_t kLanguageCatalogIndex[] = {
    [ANIKETOS_NOTIFY_LANG_ZH_HANS] = 12,
    [ANIKETOS_NOTIFY_LANG_EN] = 0,
    [ANIKETOS_NOTIFY_LANG_AR] = 1,
    [ANIKETOS_NOTIFY_LANG_ZH_HANT] = 13,
    [ANIKETOS_NOTIFY_LANG_JA] = 6,
    [ANIKETOS_NOTIFY_LANG_FR] = 4,
    [ANIKETOS_NOTIFY_LANG_DE] = 2,
    [ANIKETOS_NOTIFY_LANG_KO] = 7,
    [ANIKETOS_NOTIFY_LANG_ES] = 3,
    [ANIKETOS_NOTIFY_LANG_PT_BR] = 9,
    [ANIKETOS_NOTIFY_LANG_IT] = 5,
    [ANIKETOS_NOTIFY_LANG_RU] = 10,
    [ANIKETOS_NOTIFY_LANG_PL] = 8,
    [ANIKETOS_NOTIFY_LANG_TH] = 11,
};

_Static_assert(sizeof(kLanguageLocaleTags) / sizeof(kLanguageLocaleTags[0]) ==
                   ANIKETOS_NOTIFY_LANG_TH + 1,
               "one locale tag per language");
_Static_assert(sizeof(kLanguageCatalogIndex) /
                       sizeof(kLanguageCatalogIndex[0]) ==
                   ANIKETOS_NOTIFY_LANG_TH + 1,
               "one catalog index per language");
_Static_assert(I18N_LOCALE_COUNT == ANIKETOS_NOTIFY_LANG_TH + 1,
               "one catalog locale per language");

static atomic_int g_language = ATOMIC_VAR_INIT(ANIKETOS_NOTIFY_LANG_EN);

static int language_is_known(aniketos_notify_language_t language) {
  return language >= ANIKETOS_NOTIFY_LANG_ZH_HANS &&
         language <= ANIKETOS_NOTIFY_LANG_TH;
}

void aniketos_notify_set_language(aniketos_notify_language_t language) {
  if (!language_is_known(language)) {
    language = ANIKETOS_NOTIFY_LANG_EN;
  }
  atomic_store_explicit(&g_language, language, memory_order_relaxed);
}

aniketos_notify_language_t aniketos_notify_get_language(void) {
  return (aniketos_notify_language_t)atomic_load_explicit(&g_language,
                                                         memory_order_relaxed);
}

aniketos_notify_language_t aniketos_notify_resolve_language(
    int ui_language, int system_language) {
  switch (ui_language) {
  case 1:
    return ANIKETOS_NOTIFY_LANG_ZH_HANS;
  case 2:
    return ANIKETOS_NOTIFY_LANG_EN;
  case 3:
    return ANIKETOS_NOTIFY_LANG_AR;
  case 4:
    return ANIKETOS_NOTIFY_LANG_ZH_HANT;
  case 5:
    return ANIKETOS_NOTIFY_LANG_JA;
  case 6:
    return ANIKETOS_NOTIFY_LANG_FR;
  case 7:
    return ANIKETOS_NOTIFY_LANG_DE;
  case 8:
    return ANIKETOS_NOTIFY_LANG_KO;
  case 9:
    return ANIKETOS_NOTIFY_LANG_ES;
  case 10:
    return ANIKETOS_NOTIFY_LANG_PT_BR;
  case 11:
    return ANIKETOS_NOTIFY_LANG_IT;
  case 12:
    return ANIKETOS_NOTIFY_LANG_RU;
  case 13:
    return ANIKETOS_NOTIFY_LANG_PL;
  case 14:
    return ANIKETOS_NOTIFY_LANG_TH;
  default:
    break;
  }

  switch (system_language) {
  case 0:
    return ANIKETOS_NOTIFY_LANG_JA;
  case 2:
  case 22:
    return ANIKETOS_NOTIFY_LANG_FR;
  case 3:
  case 20:
    return ANIKETOS_NOTIFY_LANG_ES;
  case 4:
    return ANIKETOS_NOTIFY_LANG_DE;
  case 5:
    return ANIKETOS_NOTIFY_LANG_IT;
  case 7:
  case 17:
    return ANIKETOS_NOTIFY_LANG_PT_BR;
  case 8:
    return ANIKETOS_NOTIFY_LANG_RU;
  case 9:
    return ANIKETOS_NOTIFY_LANG_KO;
  case 10:
    return ANIKETOS_NOTIFY_LANG_ZH_HANT;
  case 11:
    return ANIKETOS_NOTIFY_LANG_ZH_HANS;
  case 16:
    return ANIKETOS_NOTIFY_LANG_PL;
  case 21:
    return ANIKETOS_NOTIFY_LANG_AR;
  case 27:
    return ANIKETOS_NOTIFY_LANG_TH;
  default:
    return ANIKETOS_NOTIFY_LANG_EN;
  }
}

void aniketos_notify_apply_ui_language(int ui_language, int system_language) {
  aniketos_notify_set_language(
      aniketos_notify_resolve_language(ui_language, system_language));
}

const char *aniketos_notify_locale_tag(void) {
  return kLanguageLocaleTags[aniketos_notify_get_language()];
}

const char *aniketos_notify_tr(const char *key) {
  const int locale_index =
      kLanguageCatalogIndex[aniketos_notify_get_language()];
  const size_t translation_count =
      sizeof(kTranslations) / sizeof(kTranslations[0]);
  size_t i;

  if (!key) {
    return "";
  }

  for (i = 0; i < translation_count; ++i) {
    if (strcmp(kTranslations[i].key, key) == 0) {
      return kI18nText[locale_index] + kTranslations[i].text[locale_index];
    }
  }
  return key;
}
