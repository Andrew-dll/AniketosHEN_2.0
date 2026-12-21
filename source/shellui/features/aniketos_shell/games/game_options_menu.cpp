#include "aniketos_shell/games/game_options_menu.hpp"

#include "aniketos_shell/games/sprx_game_menu.hpp"
#include "aniketos_shell/games/trophy_tools.hpp"
#include "aniketos_shell/folders/folders.hpp"
#include "aniketos_shell/home/hidden_apps.hpp"
#include "aniketos_shell/home/home_tabs_store.hpp"
#include "aniketos_shell/home/title_info.hpp"
#include "hooked_funcs.hpp"
#include "toolbox_i18n.hpp"
#include <cctype>
#include <chrono>
#include <cstring>

namespace GameOptionsMenu {
namespace {

constexpr auto kMenuGap = std::chrono::milliseconds(500);
bool s_block_added = false;
std::string s_menu_title;
std::chrono::steady_clock::time_point s_last_entry;

bool is_anchor(const std::string &id) {
  return id == "MENU_ID_APPLICATION_DELETE" || id == "MENU_ID_CHECK_PATCH";
}

std::string percent_decode(const std::string &url) {
  std::string text;
  for (size_t i = 0; i < url.size(); ++i) {
    if (url[i] == '%' && i + 2 < url.size() &&
        std::isxdigit(static_cast<unsigned char>(url[i + 1])) &&
        std::isxdigit(static_cast<unsigned char>(url[i + 2]))) {
      text += static_cast<char>(std::stoi(url.substr(i + 1, 2), nullptr, 16));
      i += 2;
    } else {
      text += url[i];
    }
  }
  return text;
}

bool valid_menu_title(const std::string &id) {
  if (!AniketosShell::TitleInfo::Valid(id))
    return false;
  for (const char c : id)
    if (std::isalpha(static_cast<unsigned char>(c)))
      return true;
  return false;
}

std::string menu_entry_title(const std::string &url) {
  const std::string text = percent_decode(url);
  std::string lower = text;
  for (char &c : lower)
    c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));

  const size_t query = lower.find('?');
  if (query != std::string::npos) {
    size_t at = query + 1;
    while (at < lower.size()) {
      size_t end = lower.find_first_of("&#", at);
      if (end == std::string::npos)
        end = lower.size();
      for (const char *key : {"titleid=", "id="}) {
        const size_t length = std::strlen(key);
        if (end - at == length + 9 &&
            lower.compare(at, length, key) == 0) {
          const std::string id = text.substr(at + length, 9);
          if (valid_menu_title(id))
            return id;
        }
      }
      at = end + 1;
    }
  }

  for (const char *key : {"titleid=", "\"titleids\":[\""}) {
    const size_t at = lower.find(key);
    if (at == std::string::npos)
      continue;
    const std::string id = text.substr(at + std::strlen(key), 9);
    if (valid_menu_title(id))
      return id;
  }
  return {};
}

std::string with_star(const std::string &text) {
  if (text.rfind("\xE2\x98\x85", 0) != 0)
    return text;
  size_t at = 3;
  while (at < text.size() && text[at] == ' ')
    ++at;
  return "\xE2\x98\x85 " + text.substr(at);
}

std::string note_title(const Entry &entry) {
  const std::string title = menu_entry_title(Mono_to_String(entry.action_url));
  if (!title.empty()) {
    s_menu_title = title;
    g_ui.current_menu_tid = title;
  }
  return title;
}

void add_row(const Entry &entry, const char *id, const char *label,
             const char *uri) {
  const std::string text = with_star(label);
  createJson(entry.inst, entry.array, mono_string_new(Root_Domain, id),
             mono_string_new(Root_Domain, text.c_str()),
             mono_string_new(Root_Domain, uri), entry.action_id, nullptr,
             entry.sub_menu, entry.enable);
}

void add_tabs_row(const Entry &entry, const std::string &title) {
  if (!AniketosShell::TitleInfo::Usable(title) || !HomeTabsStore::Allowed(title))
    return;
  const std::string label = with_star(
      std::string("\xE2\x98\x85 ") + toolbox_i18n::tr("home_tabs.menu_tabs"));
  add_row(entry, "MENU_ID_ANIKETOS_TABS", label.c_str(),
          HomeTabsStore::kMenuUri);
}

}

void OnEntry(const Entry &entry) {
  const auto now = std::chrono::steady_clock::now();
  if (now - s_last_entry > kMenuGap) {
    s_block_added = false;
    s_menu_title.clear();
  }
  s_last_entry = now;

  std::string title = note_title(entry);
  if (title.empty())
    title = s_menu_title;
  const bool game_title = AniketosShell::TitleInfo::Usable(title);

  if (entry.id == "MENU_ID_GAME_DATA_MANAGEMENT") {
    if (game_title && (title.starts_with("CUSA") || title.starts_with("PPSA"))) {
      const std::string uri = "psgamehub:main?titleId=" + title;
      add_row(entry, "MENU_ID_GAME_HUB", toolbox_i18n::tr("game_menu.game_hub"),
              uri.c_str());
    }
    return;
  }

  if (!is_anchor(entry.id) || !game_title)
    return;
  if (!s_block_added) {
    add_row(entry, "MENU_ID_CHEATS", toolbox_i18n::tr("cheats.game_menu"),
            "OnionHEN?Cheats_not_open");
    add_row(entry, "MENU_ID_ANIKETOS_PLUGINS",
            toolbox_i18n::tr("sprx.game_menu"), SprxGameMenu::kMenuUri);
    add_row(entry, "MENU_ID_TROPHY_UNLOCK_ALL",
            toolbox_i18n::tr("trophy.game_menu"), TrophyTools::kUnlockAllUri);
    add_tabs_row(entry, title);
    if (HiddenApps::FilterEnabled() && HiddenApps::Allowed(title))
      add_row(entry, "MENU_ID_ANIKETOS_HIDE",
              toolbox_i18n::tr("hideapp.game_menu"), HiddenApps::kMenuUri);
    if (home_folders_active() && Folders::Enabled())
      for (const FolderOption &option : folder_options(title))
        add_row(entry, option.id.c_str(), option.label.c_str(),
                option.url.c_str());
    s_block_added = true;
  }
  if (entry.id == "MENU_ID_CHECK_PATCH") {
    std::string running_title;
    int running_app_id = -1;
    const bool running =
        Get_Running_App_TID(running_title, running_app_id) &&
        running_title == title;
    if (!running) {
      const std::string uri = "psappinst:pat-uninstall?titleid=" + title;
      add_row(entry, "MENU_ID_REMOVE_UPDATE",
              toolbox_i18n::tr("game_menu.delete_update"), uri.c_str());
    }
  }
}

void OnEntryOptionsOff(const Entry &entry) {
  const auto now = std::chrono::steady_clock::now();
  if (now - s_last_entry > kMenuGap) {
    s_block_added = false;
    s_menu_title.clear();
  }
  s_last_entry = now;

  std::string title = note_title(entry);
  if (title.empty())
    title = s_menu_title;
  if (is_anchor(entry.id) && !s_block_added) {
    add_tabs_row(entry, title);
    if (home_folders_active() && Folders::Enabled())
      for (const FolderOption &option : folder_options(title))
        add_row(entry, option.id.c_str(), option.label.c_str(),
                option.url.c_str());
    s_block_added = true;
  }
}

}
