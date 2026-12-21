/* Copyright (C) 2025 OnionHEN / LightningMods */
#pragma once

#include <cstdarg>
#include <string>

namespace toolbox_i18n {

enum class Lang : int {
  ZhHans = 0,
  En = 1,
  Ar = 2,
  ZhHant = 3,
  Ja = 4,
  Fr = 5,
  De = 6,
  Ko = 7,
  Es = 8,
  PtBr = 9,
  It = 10,
  Ru = 11,
  Pl = 12,
  Th = 13,
};

Lang active_lang();
int active_ui_lang_value();
void apply_ui_lang(int ui_lang);
void apply_system_or_ui_lang(int ui_lang);
void set_lang(Lang lang);

const char *tr(const char *key);
std::string formatv(const char *key, va_list ap);
std::string format(const char *key, ...);
std::string confirm_phrase();

}
