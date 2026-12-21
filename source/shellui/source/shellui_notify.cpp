/* Copyright (C) 2025 OnionHEN / LightningMods */

#include "hooked_funcs.hpp"
#include <aniketos/notify.h>
#include <cstdarg>

void notify(const char *text, ...) {
  va_list args{};
  va_start(args, text);
  aniketos_notify_v(0, text, args);
  va_end(args);
}
