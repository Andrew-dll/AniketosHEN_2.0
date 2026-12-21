/* Copyright (C) 2025 OnionHEN / LightningMods */
#include "onpress.hpp"
#include "shellui_state.hpp"
#include <aniketos/ipc_client.hpp>
#include <aniketos/notify_i18n.h>

#include <string_view>

namespace {

constexpr std::string_view kCheatPrefix = "id_cheat_";
constexpr std::string_view kCheatViewPrefix = "id_cheat_view_";

OnPressResult handle_cheat_toggle(OnPressContext &ctx) {
  if (!ctx.id.starts_with(kCheatPrefix))
    return OnPressResult::NotMine;
  ctx.dirty = false;

  if (!g_ui.is_current_game_open) {
    notify("notify.cheats.game_not_running");
    return OnPressResult::Consumed;
  }

  const std::string payload = ctx.id.substr(kCheatPrefix.size());
  const size_t separator = payload.find('|');
  if (separator == std::string::npos)
    return OnPressResult::Consumed;

  const std::string session_id = payload.substr(0, separator);
  if (session_id.empty())
    return OnPressResult::Consumed;

  const std::string cheat_key = payload.substr(separator + 1);
  const bool enabled = value_as_int(ctx);
  std::string reply;
  if (IPC_Client::getInstance(true).ToggleGameCheat(session_id, cheat_key,
                                                    enabled, reply)) {
    g_ui.set_cheat_toggle(ctx.id, enabled);
    const char *name = !ctx.title.empty() ? ctx.title.c_str() : reply.c_str();
    notify("notify.cheats.toggle_banner", name,
           aniketos_notify_tr(enabled ? "notify.common.on" : "notify.common.off"));
  } else if (!reply.empty()) {
    notify("notify.cheats.engine_status", reply.c_str());
  } else {
    notify("notify.cheats.activate_failed", ctx.title.c_str());
  }
  return OnPressResult::Consumed;
}

OnPressResult handle_cheat_view(OnPressContext &ctx) {
  if (!ctx.id.starts_with(kCheatViewPrefix))
    return OnPressResult::NotMine;
  ctx.dirty = false;
  return OnPressResult::Consumed;
}

const OnPressPrefixEntry kPrefix[] = {
    {"id_cheat_view_", handle_cheat_view},
    {"id_cheat_", handle_cheat_toggle},
};

}

const OnPressPrefixEntry *onpress_cheats_prefix(size_t *count) {
  *count = sizeof(kPrefix) / sizeof(kPrefix[0]);
  return kPrefix;
}
