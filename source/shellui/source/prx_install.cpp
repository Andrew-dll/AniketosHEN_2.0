/* Copyright (C) 2025 OnionHEN / LightningMods */

#include "hooked_funcs.hpp"

#include <string>

void ReloadApp(MonoString *str) {
  const std::string title_id = Mono_to_String(str);
  notify("notify.app.reload_scenes", title_id.c_str());
  Orig_ReloadApp(str);
}
