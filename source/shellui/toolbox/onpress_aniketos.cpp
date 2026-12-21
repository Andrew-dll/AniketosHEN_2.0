/* Copyright (C) 2026 AniketosHEN */
#include "onpress.hpp"

namespace {

OnPressResult id_error_reports(OnPressContext &ctx) {
  const bool enabled = value_as_int(ctx);
  if (enabled == g_settings.reports_send)
    return OnPressResult::EarlyReturn;
  g_settings.reports_send = enabled;
  return OnPressResult::Handled;
}

OnPressResult id_cheats_visual_menu(OnPressContext &ctx) {
  const bool enabled = ctx.value == "1";
  if (enabled == g_settings.cheats_visual_menu)
    return OnPressResult::EarlyReturn;
  g_settings.cheats_visual_menu = enabled;
  return OnPressResult::Handled;
}

OnPressResult id_cheats_visual_render(OnPressContext &ctx) {
  const int render = std::atoi(ctx.value.c_str()) == 1 ? 1 : 0;
  if (render == g_settings.cheats_visual_render)
    return OnPressResult::EarlyReturn;
  g_settings.cheats_visual_render = render;
  return OnPressResult::Handled;
}

OnPressResult find_me(const char *where) {
  notify("%s", where);
  return OnPressResult::EarlyReturn;
}

const OnPressExactEntry kExact[] = {
    {"id_error_reports", id_error_reports},
    {"id_cheats_visual_menu", id_cheats_visual_menu},
    {"id_cheats_visual_render", id_cheats_visual_render},
    {"id_find_me_x",
     +[](OnPressContext &) {
       return find_me("X: @Andriushka.js, @Alex0_SH");
     }},
    {"id_find_me_discord",
     +[](OnPressContext &) {
       return find_me("Discord: fire_negus, alex0sh");
     }},
    {"id_find_me_telegram",
     +[](OnPressContext &) {
       return find_me("Telegram: t.me/user_bin_shit, t.me/miissgoodpussy");
     }},
};

}

const OnPressExactEntry *onpress_aniketos_exact(size_t *count) {
  *count = sizeof(kExact) / sizeof(kExact[0]);
  return kExact;
}
