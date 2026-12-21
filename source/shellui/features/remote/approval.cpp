#include "remote_internal.hpp"

#include "account_activator.h"
#include "aniketos_shell/core/host_scene.hpp"
#include "aniketos_shell/hardware/telemetry.hpp"
#include "aniketos_shell/shell_menu/shell_menu.hpp"
#include "aniketos_shell/system_ui/system_dialogs.hpp"
#include "onion_cjson.hpp"
#include "toolbox_i18n.hpp"

#include <aniketos/net.h>

#include <cinttypes>
#include <cstdio>
#include <mutex>

namespace RemoteBridge::detail {
namespace {

constexpr uint64_t kAnswerMs = 60000;

struct Request {
  uint32_t link = 0;
  uint32_t id = 0;
  uint64_t deadline_ms = 0;
  std::string ip;
};

struct Incoming {
  std::mutex mu;
  bool busy = false;
  bool fresh = false;
  Request request;
};

Incoming incoming;

enum class Stage { Idle, WaitForHome, Open, Abandoned };

struct Dialog {
  Stage stage = Stage::Idle;
  Request request;
  uint64_t serial = 0;
  int clear_frames = 0;
  bool menu_hidden = false;
};

Dialog dialog;

void hide_menu_for_alert() {
  if (dialog.menu_hidden || !AniketosShell::ShellMenu::IsVisible())
    return;
  dialog.menu_hidden = true;
  AniketosShell::ShellMenu::Hide();
}

void restore_menu_after_alert() {
  if (!dialog.menu_hidden)
    return;
  dialog.menu_hidden = false;
  AniketosShell::ShellMenu::Show();
}

std::string printable_ip(const char *ip) {
  if (!ip)
    return "?";
  std::string out;
  for (const char *p = ip; *p; ++p) {
    if (out.size() >= 45)
      return "?";
    const char c = *p;
    if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') ||
          (c >= 'A' && c <= 'F') || c == '.' || c == ':'))
      return "?";
    out += c;
  }
  return out.empty() ? "?" : out;
}

cJSON *identity_json() {
  const AniketosShell::Telemetry::Snapshot snapshot =
      AniketosShell::Telemetry::GetSnapshot();
  cJSON *identity = cJSON_CreateObject();
  auto add = [identity](const char *key, const std::string &value) {
    if (!value.empty())
      cJSON_AddStringToObject(identity, key, value.c_str());
  };
  add("system_name", snapshot.system_name_valid ? snapshot.system_name : "");
  add("serial", snapshot.serial_valid ? snapshot.serial : "");
  add("idps", snapshot.idps);
  add("open_psid", snapshot.open_psid);
  char mac[ANIKETOS_NET_MAC_ADDRESS_SIZE];
  if (aniketos_net_get_mac_address(mac, sizeof(mac)))
    add("mac", mac);
  Activator activator(true);
  if (activator.Valid()) {
    add("user_name", activator.currentUser.Username);
    char hex[17] = {};
    std::snprintf(hex, sizeof(hex), "%016" PRIX64,
                  static_cast<uint64_t>(activator.currentUser.accountID));
    add("account_id", hex);
  }
  return identity;
}

void finish(bool allow, const char *state, Stage next) {
  cJSON *root = cJSON_CreateObject();
  cJSON_AddBoolToObject(root, "allow", allow);
  cJSON_AddStringToObject(root, "state", state);
  if (allow)
    cJSON_AddItemToObject(root, "identity", identity_json());
  reply(dialog.request.link, dialog.request.id, true,
        onion_cjson::print_owned(root));
  dialog.stage = next;
  std::lock_guard<std::mutex> lock(incoming.mu);
  incoming.busy = false;
}

bool open_alert() {
  SystemDialogs::AlertOptions alert;
  alert.style = SystemDialogs::AlertStyle::Popup;
  alert.title = toolbox_i18n::tr("remote.approval.title");
  alert.message = toolbox_i18n::format("remote.approval.message_fmt",
                                       dialog.request.ip.c_str());
  alert.positive = toolbox_i18n::tr("remote.approval.allow");
  alert.negative = toolbox_i18n::tr("remote.approval.deny");
  if (!SystemDialogs::ShowAlert(alert))
    return false;
  dialog.serial = SystemDialogs::AlertSerial();
  return true;
}

}

bool approval_request(uint32_t link, uint32_t id, const std::string &args,
                      uint64_t deadline_ms, std::string &error_code) {
  onion_cjson::Root json(args);
  const uint64_t now = now_ms();
  if (deadline_ms <= now + 2000) {
    error_code = "bad_request";
    return false;
  }
  const uint64_t until =
      deadline_ms > now + kAnswerMs + 1000 ? now + kAnswerMs : deadline_ms - 1000;
  std::lock_guard<std::mutex> lock(incoming.mu);
  if (incoming.busy) {
    error_code = "approval_busy";
    return false;
  }
  incoming.busy = true;
  incoming.fresh = true;
  incoming.request = {
      link, id, until,
      printable_ip(json ? onion_cjson::string_item(json.get(), "ip", nullptr)
                        : nullptr)};
  return true;
}

bool identity_op(const std::string &, std::string &result, std::string &) {
  result = onion_cjson::print_owned(identity_json());
  return true;
}

void approval_tick() {
  if (dialog.stage == Stage::Idle) {
    std::unique_lock<std::mutex> lock(incoming.mu, std::try_to_lock);
    if (!lock || !incoming.fresh)
      return;
    incoming.fresh = false;
    dialog.request = incoming.request;
    dialog.stage = Stage::WaitForHome;
    dialog.clear_frames = 0;
  }
  const bool timed_out = now_ms() >= dialog.request.deadline_ms;
  int button = -1;
  switch (dialog.stage) {
  case Stage::WaitForHome:
    hide_menu_for_alert();
    if (timed_out) {
      finish(false, "expired", Stage::Idle);
      restore_menu_after_alert();
      break;
    }
    if (!AniketosShell::HomeInSight() || SystemDialogs::AlertPending()) {
      dialog.clear_frames = 0;
      break;
    }
    if (++dialog.clear_frames < 2)
      break;
    if (open_alert())
      dialog.stage = Stage::Open;
    else {
      finish(false, "expired", Stage::Idle);
      restore_menu_after_alert();
    }
    break;
  case Stage::Open:
    hide_menu_for_alert();
    if (SystemDialogs::AlertSerial() != dialog.serial) {
      finish(false, "denied", Stage::Idle);
      restore_menu_after_alert();
    } else if (SystemDialogs::PollAlert(&button)) {
      finish(button == 0, button == 0 ? "allowed" : "denied", Stage::Idle);
      restore_menu_after_alert();
    } else if (timed_out) {
      finish(false, "expired", Stage::Abandoned);
    }
    break;
  case Stage::Abandoned:
    if (SystemDialogs::AlertSerial() != dialog.serial ||
        SystemDialogs::PollAlert(&button)) {
      dialog.stage = Stage::Idle;
      restore_menu_after_alert();
    }
    break;
  case Stage::Idle:
    break;
  }
}

}
