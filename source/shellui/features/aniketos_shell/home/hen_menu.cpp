#include "aniketos_shell/home/hen_menu.hpp"

#include "aniketos_shell/core/boot_uri.hpp"
#include "aniketos_shell/core/embedded_assets.hpp"
#include "aniketos_shell/games/cheats_menu.hpp"
#include "aniketos_shell/home/internet_switch.hpp"
#include "aniketos_shell/home/package_files.hpp"
#include "aniketos_shell/system_ui/pin_lock.hpp"
#include "aniketos_shell/system_ui/popup_menu.hpp"
#include "aniketos_shell/system_ui/system_dialogs.hpp"
#include "aniketos_ui/mono_reflect.hpp"
#include "hooked_funcs.hpp"
#include "ipc.hpp"
#include "shellui_payload_state.hpp"
#include "shellui_payloads.hpp"
#include "toolbox_i18n.hpp"
#include "x5guard/diag.hpp"

#include <aniketos/distribution.h>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace Reflect = AniketosUI::Reflect;

namespace HenMenu {
namespace {

using SystemDialogs::MenuEntry;

enum class Row { Toolbox, Packages, Payloads, Cheats, Internet, Unload };

constexpr const char *kUnloadIcon = "cxml://ui3/iconid_no_operation_allowed";
constexpr const char *kPackageIcon =
    ANIKETOS_DIST_USER_DATA_ROOT "/assets/icon_xml_package.png";
constexpr const char *kDriveIcon =
    ANIKETOS_DIST_USER_DATA_ROOT "/assets/icon_xml_hardrive.png";
constexpr const char *kPayloadIcon =
    ANIKETOS_DIST_USER_DATA_ROOT "/assets/icon_xml_plugins.png";
constexpr const char *kCheatsIcon =
    ANIKETOS_DIST_USER_DATA_ROOT "/assets/icon_xml_cheats.png";
constexpr const char *kPayloadId = "payload:";
constexpr int64_t kNoRequest = -1;
constexpr int kUnloadConfirmDelayFrames = 30;

std::atomic<int64_t> s_request{kNoRequest};
uint32_t s_scene_handle = 0;
bool s_confirming_unload = false;
uint64_t s_confirm_serial = 0;
bool s_has_internet_switch = false;
bool s_internet_enabled = true;
int s_unload_countdown = 0;
bool s_menu_up = false;
uint32_t s_menu_serial = 0;
PackageFiles::Listing s_listing;
std::vector<PayloadEntry> s_payloads;
std::vector<Row> s_rows;
int s_internet_row = -1;

const char *tr(const char *key) { return toolbox_i18n::tr(key); }

void close_menu() {
  SystemDialogs::ClosePopupMenu();
  s_menu_up = false;
}

MenuEntry empty_submenu_row(const char *key, const char *where) {
  char text[200];
  std::snprintf(text, sizeof(text), tr(key), where);
  MenuEntry row{text, ""};
  row.enabled = false;
  return row;
}

MenuEntry packages_row() {
  MenuEntry packages{tr("home_menu.packages"), kPackageIcon};
  for (const PackageFiles::Place &place : s_listing.places) {
    MenuEntry where{place.shown, place.drive ? kDriveIcon : kPackageIcon};
    for (const int number : place.packages) {
      if (number < 0 ||
          static_cast<size_t>(number) >= s_listing.packages.size())
        continue;
      MenuEntry file{
          PackageFiles::Label(
              place.folder, s_listing.packages[static_cast<size_t>(number)]),
          kPackageIcon};
      file.id = std::to_string(number);
      where.children.push_back(file);
    }
    if (where.children.empty())
      where.children.push_back(
          empty_submenu_row("home_menu.packages.none", place.shown.c_str()));
    where.children.front().header = place.shown;
    packages.children.push_back(where);
  }
  if (!packages.children.empty())
    packages.children.front().header = tr("home_menu.packages.title");
  return packages;
}

MenuEntry payloads_row() {
  MenuEntry payloads{tr("home_menu.payloads"), kPayloadIcon};
  for (size_t number = 0; number < s_payloads.size(); ++number) {
    const PayloadEntry &payload = s_payloads[number];
    const bool running = shellui_payload_is_running(payload.tid.c_str());
    MenuEntry row{
        payload.name + "  ·  " +
            tr(running ? "payload.status.running" : "payload.status.stopped"),
        kPayloadIcon};
    row.id = kPayloadId + std::to_string(number);
    payloads.children.push_back(row);
  }
  if (payloads.children.empty())
    payloads.children.push_back(empty_submenu_row(
        "home_menu.payloads.none", "/data/" ANIKETOS_DIST_DIR_NAME "/payloads"));
  payloads.children.front().header = tr("home_menu.payloads.title");
  return payloads;
}

std::vector<MenuEntry> build_rows() {
  std::vector<MenuEntry> entries;
  s_rows.clear();
  entries.push_back({tr("home_menu.toolbox"), AniketosIconPath()});
  s_rows.push_back(Row::Toolbox);
  entries.push_back(packages_row());
  s_rows.push_back(Row::Packages);
  entries.push_back(payloads_row());
  s_rows.push_back(Row::Payloads);
  if (s_scene_handle) {
    entries.push_back({tr("home_menu.cheats"), kCheatsIcon});
    s_rows.push_back(Row::Cheats);
  }
  s_internet_row = static_cast<int>(entries.size());
  MenuEntry internet{tr("home_menu.internet"),
                     InternetIconPath(s_internet_enabled)};
  internet.is_switch = s_has_internet_switch;
  internet.value = s_internet_enabled;
  internet.enabled = s_has_internet_switch;
  entries.push_back(std::move(internet));
  s_rows.push_back(Row::Internet);
  entries.push_back({tr("home_menu.unload"), kUnloadIcon});
  s_rows.push_back(Row::Unload);
  return entries;
}

void open_menu(MonoObject *scene) {
  X5Guard::Diag::Scope scope("HenMenu");
  bool internet = true;
  const bool internet_known = InternetSwitch::Read(&internet);
  s_has_internet_switch = internet_known;
  s_internet_enabled = internet;
  s_listing = PackageFiles::Find();
  s_payloads = shellui_scan_payloads();
  close_menu();
  std::string failure;
  s_menu_up = SystemDialogs::ShowPopupMenu(build_rows(), ANIKETOS_DIST_NAME,
                                           &failure, scene, true);
  s_menu_serial = SystemDialogs::PopupMenuSerial();
  if (!s_menu_up) {
    X5Guard::Diag::FeatureOff("HenMenu", "popup menu not shown (" + failure +
                                             "), Toolbox opened instead");
    shellui_open_toolbox();
  }
}

void follow_internet_switch() {
  bool wanted = s_internet_enabled;
  if (!s_menu_up || !s_has_internet_switch || s_internet_row < 0 ||
      !SystemDialogs::PopupMenuSwitchValue(s_internet_row, &wanted) ||
      wanted == s_internet_enabled)
    return;
  if (!InternetSwitch::Set(wanted)) {
    SystemDialogs::SetPopupMenuSwitch(s_internet_row, s_internet_enabled);
    return;
  }
  s_internet_enabled = wanted;
  SystemDialogs::SetPopupMenuEntryIcon(s_internet_row,
                                       InternetIconPath(wanted));
  notify("%s", tr(wanted ? "home_menu.internet.enabled"
                         : "home_menu.internet.disabled"));
}

void toggle_payload(int number) {
  if (number < 0 || static_cast<size_t>(number) >= s_payloads.size())
    return;
  const PayloadEntry payload = s_payloads[static_cast<size_t>(number)];
  close_menu();
  const bool stopped = shellui_payload_stop(payload);
  if (!stopped)
    shellui_payload_start(payload);
}

void install_package(int number) {
  if (number < 0 || static_cast<size_t>(number) >= s_listing.packages.size())
    return;
  const std::string path = s_listing.packages[static_cast<size_t>(number)];
  close_menu();
  (void)PackageFiles::Start(path);
}

void handle_submenu_choice() {
  std::string chosen;
  if (!s_menu_up || !SystemDialogs::PollPopupSubmenu(&chosen))
    return;
  const size_t payload_prefix = std::strlen(kPayloadId);
  if (chosen.compare(0, payload_prefix, kPayloadId) == 0) {
    toggle_payload(std::atoi(chosen.c_str() + payload_prefix));
  } else {
    install_package(std::atoi(chosen.c_str()));
  }
}

void confirm_unload(MonoObject *scene) {
  SystemDialogs::AlertOptions confirm;
  confirm.style = SystemDialogs::AlertStyle::Popup;
  confirm.title = tr("home_menu.unload");
  confirm.message = tr("home_menu.unload.confirm");
  confirm.positive = tr("home_menu.unload.yes");
  confirm.negative = tr("home_menu.unload.no");
  s_confirming_unload = SystemDialogs::ShowAlert(confirm, nullptr, scene);
  if (s_confirming_unload)
    s_confirm_serial = SystemDialogs::AlertSerial();
}

void handle_row_choice(MonoObject *scene) {
  int choice = -1;
  if (!s_menu_up || !SystemDialogs::PollPopupMenu(&choice) || choice < 0 ||
      static_cast<size_t>(choice) >= s_rows.size())
    return;
  const Row row = s_rows[static_cast<size_t>(choice)];
  switch (row) {
  case Row::Toolbox:
    close_menu();
    shellui_open_toolbox();
    break;
  case Row::Packages:
  case Row::Payloads:
    break;
  case Row::Cheats:
    close_menu();
    AniketosShell::CheatsMenu::OpenFromControlCenter(scene);
    break;
  case Row::Internet:
    break;
  case Row::Unload:
    close_menu();
    confirm_unload(scene);
    break;
  }
}

}

bool Available() { return SystemDialogs::PopupMenuAvailable(); }

void Request(MonoObject *scene) {
  uint32_t handle = 0;
  Reflect::Hold(handle, scene);
  const int64_t replaced = s_request.exchange(handle, std::memory_order_acq_rel);
  if (replaced > 0) {
    uint32_t stale = static_cast<uint32_t>(replaced);
    Reflect::Release(stale);
  }
}

void Tick() {
  const int64_t request =
      s_request.exchange(kNoRequest, std::memory_order_acq_rel);
  if (request != kNoRequest) {
    Reflect::Release(s_scene_handle);
    s_scene_handle = static_cast<uint32_t>(request);
  }
  MonoObject *scene = Reflect::Target(s_scene_handle);
  if (request != kNoRequest)
    PinLock::Require(+[] { open_menu(Reflect::Target(s_scene_handle)); });

  if (s_menu_up && SystemDialogs::PopupMenuSerial() != s_menu_serial)
    s_menu_up = false;

  follow_internet_switch();

  if (s_menu_up && SystemDialogs::PopupMenuDismissed())
    s_menu_up = false;

  handle_submenu_choice();
  handle_row_choice(scene);

  if (s_confirming_unload) {
    if (SystemDialogs::AlertSerial() != s_confirm_serial) {
      s_confirming_unload = false;
    } else {
      int button = -1;
      if (SystemDialogs::PollAlert(&button)) {
        s_confirming_unload = false;
        if (button == 0)
          s_unload_countdown = kUnloadConfirmDelayFrames;
      }
    }
  }
  if (s_unload_countdown > 0 && --s_unload_countdown == 0)
    IPC_Client::getInstance(false).ShutdownStack();
}

}
