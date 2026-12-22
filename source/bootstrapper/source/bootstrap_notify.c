/* Copyright (C) 2026 OnionHEN / LightningMods */

#include "bootstrap_notify.h"

#include <aniketos/notify.h>
#include <aniketos/version.h>

#include <stdarg.h>

void bootstrap_notify(const char *text, ...) {
  va_list args;
  va_start(args, text);
  aniketos_notify_v(0, text, args);
  va_end(args);
}

void bootstrap_notify_welcome(void) {
  aniketos_notify_rich_toast(
      "Welcome to AniketosHEN " ANIKETOSHEN_VERSION "!",
      "Made by Andriushka.exe & AlexZero", ANIKETOS_NOTIFY_ICON_PATH,
      "download", "588193128");
}
