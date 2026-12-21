/*
Copyright (C) 2026 ItsJokerZz

This program is free software; you can redistribute it and/or modify it
under the terms of the GNU General Public License as published by the
Free Software Foundation; either version 3, or (at your option) any
later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program; see the file COPYING. If not, see
<http://www.gnu.org/licenses/>.
*/

#include "aniketos_shell/system_ui/disc_player.hpp"

#include "aniketos_ui/mono_reflect.hpp"
#include "hooked_funcs.hpp"
#include <aniketos/settings.hpp>

#include <cstdint>

extern "C" {
int sceLncUtilGetAppId(const char *title_id);
uint32_t sceLncUtilKillApp(uint32_t app_id);
}

namespace DiscPlayer {
namespace {

namespace Reflect = AniketosUI::Reflect;

constexpr const char *kDiscPlayerTitleId = "NPXS40140";

bool eject_disc() {
  MonoClass *utility =
      AppSystem_img ? mono_class_from_name(AppSystem_img,
                                           "Sce.Vsh.ShellUI.AppSystem",
                                           "Utility")
                    : nullptr;
  MonoMethod *eject_method =
      Reflect::DeclaredMethod(utility, "EjectDisc", 0);
  if (!eject_method || !mono_runtime_invoke)
    return false;
  MonoObject *exception = nullptr;
  mono_runtime_invoke(eject_method, nullptr, nullptr, &exception);
  return exception == nullptr;
}

}

void Tick() {
  static bool handled = false;
  const bool close_player = g_settings.disc_close_player;
  const bool eject_requested = g_settings.disc_eject;
  if (!close_player && !eject_requested) {
    handled = false;
    return;
  }
  const int app_id = sceLncUtilGetAppId(kDiscPlayerTitleId);
  if (app_id <= 0)
    return;
  if (handled)
    return;
  handled = true;
  if (close_player)
    (void)sceLncUtilKillApp(static_cast<uint32_t>(app_id));
  if (eject_requested)
    (void)eject_disc();
}

}
