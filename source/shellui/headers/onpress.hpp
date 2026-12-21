/* Copyright (C) 2025 OnionHEN / LightningMods */

#pragma once

#include "shellui_types.hpp"
#include "hooked_funcs.hpp"
#include <cstddef>
#include <cstdlib>
#include <string>

struct OnPressContext {
  MonoObject *instance = nullptr;
  MonoObject *element = nullptr;
  MonoObject *event = nullptr;
  std::string id;
  std::string value;
  std::string title;
  bool reload_main = false;
  bool reload_util = false;
  bool dirty = true;
};

enum class OnPressResult {
  Handled,
  Consumed,
  EarlyReturn,
  NotMine,
};

using OnPressHandler = OnPressResult (*)(OnPressContext &ctx);

struct OnPressExactEntry {
  const char *id;
  OnPressHandler handler;
};

struct OnPressPrefixEntry {
  const char *prefix;
  OnPressHandler handler;
};

const OnPressExactEntry *onpress_overlay_exact(size_t *count);
const OnPressExactEntry *onpress_network_exact(size_t *count);
const OnPressExactEntry *onpress_system_exact(size_t *count);
const OnPressExactEntry *onpress_misc_root_exact(size_t *count);
const OnPressExactEntry *onpress_aniketos_exact(size_t *count);
const OnPressExactEntry *onpress_account_exact(size_t *count);

const OnPressPrefixEntry *onpress_payloads_prefix(size_t *count);
const OnPressPrefixEntry *onpress_cheats_prefix(size_t *count);
const OnPressPrefixEntry *onpress_sprx_prefix(size_t *count);
const OnPressPrefixEntry *onpress_kbm_prefix(size_t *count);

const OnPressExactEntry *onpress_plugins_exact(size_t *count);
const OnPressPrefixEntry *onpress_plugins_prefix(size_t *count);

const OnPressExactEntry *onpress_payload_center_exact(size_t *count);
const OnPressPrefixEntry *onpress_payload_center_prefix(size_t *count);

const OnPressExactEntry *onpress_update_exact(size_t *count);
const OnPressExactEntry *onpress_connect_exact(size_t *count);
const OnPressPrefixEntry *onpress_connect_prefix(size_t *count);
const OnPressPrefixEntry *onpress_update_prefix(size_t *count);
const OnPressExactEntry *onpress_bt_audio_exact(size_t *count);
const OnPressPrefixEntry *onpress_bt_audio_prefix(size_t *count);
const OnPressExactEntry *onpress_folders_exact(size_t *count);
const OnPressPrefixEntry *onpress_folders_prefix(size_t *count);

bool shellui_payload_set_autostart(PayloadEntry &entry, bool enabled);

OnPressResult onpress_kstuff_autoload(OnPressContext &ctx);
OnPressResult onpress_delete_kstuff(OnPressContext &ctx);

inline bool value_as_int(const OnPressContext &ctx) {
  return std::atoi(ctx.value.c_str()) != 0;
}
