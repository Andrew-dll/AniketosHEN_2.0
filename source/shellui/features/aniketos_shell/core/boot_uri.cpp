#include "aniketos_shell/core/boot_uri.hpp"

#include "aniketos_shell/folders/folders.hpp"
#include "aniketos_shell/games/sprx_game_menu.hpp"
#include "aniketos_shell/games/trophy_tools.hpp"
#include "aniketos_shell/home/hen_menu.hpp"
#include "aniketos_shell/home/hidden_apps.hpp"
#include "aniketos_shell/home/home_tabs_store.hpp"
#include "debug_settings_route_runtime.hpp"
#include "hooked_funcs.hpp"

#include <aniketos/lnc.h>

static int s_toolbox_boot_opt = 0;

static void close_running_app() {
  std::string running;
  int app_id = -1;
  if (Get_Running_App_TID(running, app_id) && app_id > 0)
    (void)sceLncUtilKillApp(static_cast<uint32_t>(app_id));
}

bool shellui_open_toolbox() {
  if (boot_orig_2)
    return boot_orig_2(
        mono_string_new(Root_Domain,
                        shellui_debug_settings_toolbox_uri_simple()),
        s_toolbox_boot_opt);
  if (boot_orig)
    return boot_orig(
        mono_string_new(Root_Domain, shellui_debug_settings_toolbox_uri()),
        s_toolbox_boot_opt, nullptr);
  return false;
}

namespace BootUri {

bool Handle(const std::string &uri, bool is_top_nav, int opt) {
  if (uri.find("aniketosClose=1") != std::string::npos) {
    close_running_app();
    return true;
  }
  switch (handle_folder_uri(uri)) {
  case FolderUri::NotOurs:
    break;
  case FolderUri::Done:
  case FolderUri::OpenRename:
    return true;
  case FolderUri::OpenPick:
    Folders::OpenSettingsPage("folder_pick.xml");
    return true;
  case FolderUri::OpenEdit: {
    const int slot = folder_draft().slot;
    if (slot >= 0)
      Folders::OpenSettingsPage(kFolderSortFile + std::to_string(slot) +
                                ".xml");
    return true;
  }
  }
  if (HomeTabsStore::HandleUri(uri, g_ui.current_menu_tid))
    return true;
  if (uri == HiddenApps::kMenuUri) {
    HiddenApps::RequestHide(g_ui.current_menu_tid);
    return true;
  }
  if (uri == SprxGameMenu::kMenuUri) {
    SprxGameMenu::Request(g_ui.current_menu_tid);
    return true;
  }
  if (uri == TrophyTools::kUnlockAllUri) {
    TrophyTools::RequestUnlockAll(g_ui.current_menu_tid);
    return true;
  }
  if (HenMenu::Available() && is_top_nav) {
    s_toolbox_boot_opt = opt;
    HenMenu::Request();
    return true;
  }
  return false;
}

}
