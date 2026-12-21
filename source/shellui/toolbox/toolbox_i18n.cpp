/* Copyright (C) 2025 OnionHEN / LightningMods */

#include "toolbox_i18n.hpp"

#include <aniketos/notify_i18n.h>

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <mutex>

#ifdef ANIKETOS_HOST_TEST
extern "C" int sceSystemServiceParamGetInt(int param_id, int *value);
#else
#include "external_symbols.hpp"
#endif

namespace toolbox_i18n {
namespace {

#include "toolbox_i18n_catalog.inc"

constexpr size_t kIndexSlots = 4096;

uint32_t key_hash(const char *key) {
  uint32_t hash = 2166136261u;
  for (; *key; ++key) {
    hash ^= static_cast<unsigned char>(*key);
    hash *= 16777619u;
  }
  return hash;
}

const Entry *const *entry_index() {
  static const Entry *slots[kIndexSlots];
  static std::once_flag once;
  std::call_once(once, [] {
    static_assert(sizeof(kTable) / sizeof(kTable[0]) * 2 < kIndexSlots);
    for (const Entry &entry : kTable) {
      size_t slot = key_hash(entry.key) & (kIndexSlots - 1);
      while (slots[slot])
        slot = (slot + 1) & (kIndexSlots - 1);
      slots[slot] = &entry;
    }
  });
  return slots;
}

const Entry *find_entry(const char *key) {
  if (!key)
    return nullptr;
  const Entry *const *slots = entry_index();
  for (size_t slot = key_hash(key) & (kIndexSlots - 1); slots[slot];
       slot = (slot + 1) & (kIndexSlots - 1)) {
    if (std::strcmp(slots[slot]->key, key) == 0)
      return slots[slot];
  }
  return nullptr;
}

struct LanguageInfo {
  aniketos_notify_language_t notify;
  int ui_value;
  const char *locale_id;
};

constexpr LanguageInfo kLanguages[] = {
    {ANIKETOS_NOTIFY_LANG_ZH_HANS, 1, "zh-Hans"},
    {ANIKETOS_NOTIFY_LANG_EN, 2, "en"},
    {ANIKETOS_NOTIFY_LANG_AR, 3, "ar"},
    {ANIKETOS_NOTIFY_LANG_ZH_HANT, 4, "zh-Hant"},
    {ANIKETOS_NOTIFY_LANG_JA, 5, "ja"},
    {ANIKETOS_NOTIFY_LANG_FR, 6, "fr"},
    {ANIKETOS_NOTIFY_LANG_DE, 7, "de"},
    {ANIKETOS_NOTIFY_LANG_KO, 8, "ko"},
    {ANIKETOS_NOTIFY_LANG_ES, 9, "es"},
    {ANIKETOS_NOTIFY_LANG_PT_BR, 10, "pt-BR"},
    {ANIKETOS_NOTIFY_LANG_IT, 11, "it"},
    {ANIKETOS_NOTIFY_LANG_RU, 12, "ru"},
    {ANIKETOS_NOTIFY_LANG_PL, 13, "pl"},
    {ANIKETOS_NOTIFY_LANG_TH, 14, "th"},
};

constexpr size_t kLanguageCount = sizeof(kLanguages) / sizeof(kLanguages[0]);
static_assert(kLanguageCount == static_cast<size_t>(Lang::Th) + 1);

constexpr bool valid_lang(Lang lang) {
  return static_cast<int>(lang) >= static_cast<int>(Lang::ZhHans) &&
         static_cast<int>(lang) <= static_cast<int>(Lang::Th);
}

constexpr const LanguageInfo &language_info(Lang lang) {
  return kLanguages[static_cast<size_t>(lang)];
}

Lang lang_from_notify(aniketos_notify_language_t notify) {
  for (size_t i = 0; i < kLanguageCount; ++i) {
    if (kLanguages[i].notify == notify)
      return static_cast<Lang>(i);
  }
  return Lang::En;
}

aniketos_notify_language_t notify_from_lang(Lang lang) {
  return valid_lang(lang) ? language_info(lang).notify
                          : ANIKETOS_NOTIFY_LANG_EN;
}

Lang lang_from_ui_value(int ui_value) {
  for (size_t i = 0; i < kLanguageCount; ++i) {
    if (kLanguages[i].ui_value == ui_value)
      return static_cast<Lang>(i);
  }
  return Lang::ZhHans;
}

const char *locale_id_for_lang(Lang lang) {
  return valid_lang(lang) ? language_info(lang).locale_id : "en";
}

int locale_index_for_lang(Lang lang) {
  const char *id = locale_id_for_lang(lang);
  for (int i = 0; i < I18N_LOCALE_COUNT; ++i) {
    if (std::strcmp(kI18nLocaleIds[i], id) == 0)
      return i;
  }
  return kI18nLocaleFallback;
}

constexpr int kSystemServiceParamIdLang = 1;

bool read_system_language(int &out) {
#ifndef ANIKETOS_HOST_TEST
  if (!sceSystemServiceParamGetInt)
    return false;
#endif
  int language = 0;
  const int result =
      sceSystemServiceParamGetInt(kSystemServiceParamIdLang, &language);
  if (result < 0 || language < 0)
    return false;
  out = language;
  return true;
}

}

Lang active_lang() { return lang_from_notify(aniketos_notify_get_language()); }

int active_ui_lang_value() { return language_info(active_lang()).ui_value; }

void set_lang(Lang lang) {
  if (!valid_lang(lang))
    lang = Lang::ZhHans;
  aniketos_notify_set_language(notify_from_lang(lang));
}

void apply_ui_lang(int ui_lang) { set_lang(lang_from_ui_value(ui_lang)); }

void apply_system_or_ui_lang(int ui_lang) {
  if (ui_lang != 0) {
    apply_ui_lang(ui_lang);
    return;
  }

  int system_language = 0;
  if (!read_system_language(system_language))
    return;
  set_lang(
      lang_from_notify(aniketos_notify_resolve_language(0, system_language)));
}

const char *tr(const char *key) {
  const Entry *entry = find_entry(key);
  if (!entry)
    return key ? key : "";
  const int index = locale_index_for_lang(active_lang());
  return kI18nText[index] + entry->text[index];
}

std::string formatv(const char *key, va_list ap) {
  const char *fmt = tr(key);
  va_list measure;
  va_copy(measure, ap);
  const int needed = std::vsnprintf(nullptr, 0, fmt, measure);
  va_end(measure);
  if (needed <= 0)
    return {};
  std::string out(static_cast<size_t>(needed), '\0');
  std::vsnprintf(out.data(), out.size() + 1, fmt, ap);
  return out;
}

std::string format(const char *key, ...) {
  va_list ap;
  va_start(ap, key);
  std::string out = formatv(key, ap);
  va_end(ap);
  return out;
}

std::string confirm_phrase() {
  return std::string(tr("pkg.msg.ok")) + "," + tr("pkg.msg.cancel");
}

}
