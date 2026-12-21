#include "payload_center.hpp"

#include "aniketos_shell/system_ui/popup_menu.hpp"
#include "aniketos_shell/system_ui/system_dialogs.hpp"
#include "hooked_funcs.hpp"
#include "shellui_payloads.hpp"
#include "toolbox_i18n.hpp"

#include <aniketos/distribution.h>
#include <aniketos/payload_config.h>

#include <cstdlib>
#include <string>
#include <string_view>
#include <unistd.h>
#include <utility>
#include <vector>

namespace aniketos::shellui::payload_center {
namespace {

using SystemDialogs::MenuEntry;

constexpr int kDelays[] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 15};
constexpr const char *kClockGlyph = "\xEF\xA1\xB6  ";
constexpr const char *kCheckedIcon = "cxml://ui3/iconid_done_checked";
constexpr const char *kRemoveIcon = "cxml://ui3/iconid_delete";
constexpr std::string_view kDelayIdPrefix = "pldc_delay:";
constexpr const char *kRemoveId = "pldc_remove";
constexpr const char *kAutostartSuffix = ".auto_start";

struct Menu {
  bool open = false;
  uint32_t serial = 0;
  std::string id;
};

Menu s_menu;

const PayloadEntry *find_enabled(const std::vector<PayloadEntry> &list,
                                 const std::string &id) {
  for (const auto &entry : list) {
    if (entry.id == id &&
        access((entry.shellui_path + kAutostartSuffix).c_str(), F_OK) == 0) {
      return &entry;
    }
  }
  return nullptr;
}

bool removable(const PayloadEntry &entry) {
  return entry.path.rfind(ANIKETOS_DIST_DATA_ROOT "/payloads/", 0) == 0;
}

std::string delay_text(int seconds) {
  return seconds > 0
             ? toolbox_i18n::format("payload_center.options.delay_choice_fmt",
                                     seconds)
             : toolbox_i18n::tr("payload_center.delay_none");
}

std::vector<MenuEntry> rows(const PayloadEntry &entry) {
  const int delay = entry.config.delay_seconds;
  MenuEntry delay_row{
      kClockGlyph +
          (delay > 0 ? toolbox_i18n::format("payload_center.options.delay_fmt",
                                            delay)
                     : std::string(
                           toolbox_i18n::tr("payload_center.delay_none"))),
      ""};
  for (const int seconds : kDelays) {
    MenuEntry choice{delay_text(seconds),
                     seconds == delay ? kCheckedIcon : ""};
    choice.id = std::string(kDelayIdPrefix) + std::to_string(seconds);
    delay_row.children.push_back(std::move(choice));
  }
  delay_row.children.front().header =
      toolbox_i18n::tr("payload_center.options.delay_title");

  const bool deletes = removable(entry);
  MenuEntry remove_row{
      toolbox_i18n::tr(deletes ? "payload_center.options.remove"
                               : "payload_center.options.remove_autostart"),
      kRemoveIcon};
  MenuEntry confirm{
      deletes ? toolbox_i18n::format("payload_center.options.remove_confirm_fmt",
                                     entry.name.c_str())
              : toolbox_i18n::tr("payload_center.options.remove_autostart"),
      kRemoveIcon};
  confirm.id = kRemoveId;
  confirm.header = toolbox_i18n::tr(
      deletes ? "payload_center.options.remove_title"
              : "payload_center.options.remove_autostart_title");
  remove_row.children.push_back(std::move(confirm));
  return {std::move(delay_row), std::move(remove_row)};
}

void set_delay(const PayloadEntry &entry, int seconds) {
  AniketosPayloadConfig config{};
  if (!aniketos_payload_config_load(entry.shellui_path.c_str(), &config)) {
    notify("notify.payload.config_save_failed", entry.name.c_str());
    return;
  }
  config.delay_seconds = seconds;
  if (!aniketos_payload_config_save(entry.shellui_path.c_str(), &config))
    notify("notify.payload.config_save_failed", entry.name.c_str());
}

void remove_entry(const PayloadEntry &entry) {
  if (removable(entry)) {
    if (!remove_installed(entry.id, entry.name))
      notify("notify.payload_center.remove_failed");
    return;
  }
  if (unlink((entry.shellui_path + kAutostartSuffix).c_str()) != 0)
    notify("notify.payload_center.remove_failed");
}

void close_menu() {
  if (s_menu.open && SystemDialogs::PopupMenuSerial() == s_menu.serial)
    SystemDialogs::ClosePopupMenu();
  s_menu = {};
}

}

bool open_autostart_options(const std::string &id) {
  close_menu();
  const auto list = shellui_scan_payloads();
  const PayloadEntry *entry = find_enabled(list, id);
  if (!entry)
    return false;
  if (!SystemDialogs::ShowPopupMenu(rows(*entry), entry->name, nullptr,
                                    SystemDialogs::FocusedScene(), true)) {
    return false;
  }
  s_menu = {true, SystemDialogs::PopupMenuSerial(), id};
  return true;
}

void tick_autostart_options() {
  if (!s_menu.open)
    return;
  if (SystemDialogs::PopupMenuSerial() != s_menu.serial ||
      SystemDialogs::PopupMenuDismissed()) {
    s_menu = {};
    return;
  }
  std::string chosen;
  if (!SystemDialogs::PollPopupSubmenu(&chosen))
    return;
  const std::string id = s_menu.id;
  close_menu();
  const auto list = shellui_scan_payloads();
  const PayloadEntry *entry = find_enabled(list, id);
  if (!entry)
    return;
  if (chosen.starts_with(kDelayIdPrefix))
    set_delay(*entry, std::atoi(chosen.c_str() + kDelayIdPrefix.size()));
  else if (chosen == kRemoveId)
    remove_entry(*entry);
  request_autostart_refresh("id_pldc_move_" + id);
}

}
