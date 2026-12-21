#include "aniketos_shell/system_ui/pin_lock.hpp"

#include "aniketos_shell/system_ui/pin_lock_core.hpp"
#include "aniketos_shell/system_ui/system_dialogs.hpp"
#include "aniketos_ui/small_file.hpp"
#include "hooked_funcs.hpp"
#include "toolbox_i18n.hpp"
#include "toolbox_navigation.hpp"
#include "x5guard/diag.hpp"

#include <aniketos/distribution.h>
#include <aniketos/fs.h>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <string>
#include <string_view>
#include <unistd.h>

namespace PinLock {
namespace {

using namespace PinLockCore;

constexpr const char *kRecordPath = ANIKETOS_DIST_USER_DATA_ROOT "/pin_lock";
constexpr const char *kUsbOverride = "/mnt/usb0/no_pin_lock";
constexpr const char *kIcon =
    ANIKETOS_DIST_USER_DATA_ROOT "/assets/icon_xml_account.png";
constexpr int kChainFrames = 20;
constexpr int kUserCheckFrames = 60;

enum class Goal { None, Unlock, Set, Remove };
enum class Step { Current, New, Repeat };

Session s_session;
Goal s_goal = Goal::None;
Step s_step = Step::Current;
void (*s_on_unlocked)() = nullptr;
uint64_t s_token = 0;
std::string s_new_pin;
int s_chain_frames = 0;
std::string s_locked_resource;
int64_t s_last_tick_time = 0;
int s_user_check_counter = 0;

const char *tr(const char *key) { return toolbox_i18n::tr(key); }
void say(const char *key) { notify("%s", tr(key)); }
int64_t unix_time() { return static_cast<int64_t>(std::time(nullptr)); }

int foreground_user() {
  int uid = -1;
  return sceUserServiceGetForegroundUser(&uid) == 0 ? uid : -1;
}

bool read_record(std::string &record) {
  return AniketosUI::ReadSmallFile(kRecordPath, 256, record) &&
         !record.empty();
}

bool pin_enabled() {
  std::string record;
  return read_record(record) && !if_exists(kUsbOverride);
}

void lock_session() { s_session = {}; }

void unlock_session() {
  s_session = {true, unix_time(), foreground_user()};
}

bool is_locked() {
  if (!pin_enabled())
    return false;
  if (s_session.unlocked &&
      !StillOpen(s_session, unix_time(), foreground_user()))
    lock_session();
  return !s_session.unlocked;
}

bool has_access() {
  if (is_locked())
    return false;
  if (s_session.unlocked)
    s_session.last_use = unix_time();
  return true;
}

const char *prompt_message_key() {
  if (s_goal == Goal::Unlock)
    return "pin.ask.unlock";
  if (s_step == Step::Current)
    return "pin.ask.current";
  if (s_step == Step::New)
    return "pin.ask.new";
  return "pin.ask.repeat";
}

void open_prompt() {
  X5Guard::Diag::Scope scope("PinLock");
  SystemDialogs::PromptOptions options;
  options.title = tr("pin.group");
  options.message = tr(prompt_message_key());
  options.positive = tr("pkg.msg.ok");
  options.negative = tr("pkg.msg.cancel");
  std::string failure;
  s_token = 0;
  if (!SystemDialogs::ShowPrompt(options, &failure,
                                 SystemDialogs::FocusedScene(), &s_token)) {
    X5Guard::Diag::FeatureOff("PinLock", "PIN prompt not shown: " + failure);
    say("pin.prompt_failed");
    s_goal = Goal::None;
  }
}

void begin_goal(Goal goal, void (*on_unlocked)()) {
  if (s_goal != Goal::None &&
      (s_chain_frames > 0 || SystemDialogs::PromptPending(s_token)))
    return;
  s_goal = goal;
  s_on_unlocked = on_unlocked;
  s_new_pin.clear();
  s_chain_frames = 0;
  s_step = goal == Goal::Set && !pin_enabled() ? Step::New : Step::Current;
  open_prompt();
}

void delete_record() {
  if (unlink(kRecordPath) != 0 && if_exists(kRecordPath)) {
    say("pin.save_failed");
    return;
  }
  lock_session();
  say("pin.removed");
}

void store_record(const std::string &pin) {
  timespec real{}, monotonic{};
  clock_gettime(CLOCK_REALTIME, &real);
  clock_gettime(CLOCK_MONOTONIC, &monotonic);
  char seed[96];
  std::snprintf(seed, sizeof(seed), "%lld.%ld.%lld.%ld.%d.%p",
                static_cast<long long>(real.tv_sec), real.tv_nsec,
                static_cast<long long>(monotonic.tv_sec), monotonic.tv_nsec,
                getpid(), static_cast<void *>(&real));
  const std::string record = MakeRecord(Sha256Hex(seed).substr(0, 32), pin);
  if (!write_file_atomic(kRecordPath, record.data(), record.size())) {
    say("pin.save_failed");
    return;
  }
  unlock_session();
  say("pin.saved");
}

void handle_answer(bool confirmed, const std::string &typed) {
  const Goal goal = s_goal;
  s_goal = Goal::None;
  if (!confirmed)
    return;
  std::string record;
  switch (s_step) {
  case Step::Current:
    if (!read_record(record) || !Matches(record, typed)) {
      say("pin.wrong");
      return;
    }
    if (goal == Goal::Unlock) {
      unlock_session();
      void (*on_unlocked)() = s_on_unlocked;
      s_on_unlocked = nullptr;
      if (on_unlocked)
        on_unlocked();
    } else if (goal == Goal::Remove) {
      delete_record();
    } else {
      s_goal = goal;
      s_step = Step::New;
      s_chain_frames = kChainFrames;
    }
    return;
  case Step::New:
    if (!ValidPin(typed)) {
      say("pin.invalid");
      return;
    }
    s_new_pin = typed;
    s_goal = goal;
    s_step = Step::Repeat;
    s_chain_frames = kChainFrames;
    return;
  case Step::Repeat:
    if (typed != s_new_pin)
      say("pin.mismatch");
    else
      store_record(typed);
    s_new_pin.clear();
    return;
  }
}

void open_locked_resource() {
  std::string_view relative;
  if (toolbox::settings_plugins_relative(s_locked_resource, &relative)) {
    std::string path(relative);
    const size_t extension = path.rfind('.');
    if (extension != std::string::npos) {
      for (size_t i = 0; i < extension; ++i)
        if (path[i] == '.')
          path[i] = '/';
    }
    if (toolbox_push_resource(path.c_str()))
      return;
  }
  say("pin.unlocked");
}

}

void Require(void (*then)()) {
  if (has_access()) {
    then();
    return;
  }
  begin_goal(Goal::Unlock, then);
}

bool Blocks(toolbox::Page page, bool dynamic_page) {
  using toolbox::Page;
  if (!dynamic_page &&
      (page == Page::None || page == Page::SuperuserPass ||
       page == Page::CheatProgress || page == Page::PluginProgress ||
       page == Page::PayloadProgress || page == Page::HenUpdateProgress))
    return false;
  return !has_access();
}

std::string LockedPageXml(const std::string &resource) {
  s_locked_resource = resource;
  const bool debug_settings =
      resource.find("debug_settings.xml") != std::string::npos;
  ps5ui::Page page(debug_settings ? "id_debug_settings" : "id_pin_locked",
                   tr("root.title"));
  page.root_focus("id_pin_unlock");
  page.label("id_pin_locked_info", tr("pin.locked"), ps5ui::Style::Center)
      .button("id_pin_unlock", tr("pin.unlock"), std::nullopt, std::nullopt,
              kIcon);
  return page.build();
}

void AppendRows(ps5ui::Group &g) {
  g.group(
      "id_pin_lock", tr("pin.group"),
      [](ps5ui::Group &p) {
        p.label("id_pin_about", tr("pin.about"))
            .button("id_pin_set", tr("pin.set"), std::nullopt, std::nullopt,
                    kIcon)
            .button("id_pin_remove", tr("pin.remove"), std::nullopt,
                    std::nullopt, kIcon);
      },
      tr(pin_enabled() ? "vsh.common.on" : "vsh.common.off"), kIcon,
      "id_pin_set");
}

bool HandlePress(const std::string &id) {
  if (id == "id_pin_unlock") {
    if (is_locked())
      begin_goal(Goal::Unlock, open_locked_resource);
    else
      open_locked_resource();
  } else if (id == "id_pin_set") {
    begin_goal(Goal::Set, nullptr);
  } else if (id == "id_pin_remove") {
    std::string record;
    if (!read_record(record))
      say("pin.none");
    else if (!pin_enabled())
      delete_record();
    else
      begin_goal(Goal::Remove, nullptr);
  } else {
    return false;
  }
  return true;
}

void Tick() {
  const int64_t now_seconds = unix_time();
  if (s_last_tick_time && now_seconds - s_last_tick_time > kRestGapSeconds)
    lock_session();
  s_last_tick_time = now_seconds;
  if (s_session.unlocked && ++s_user_check_counter >= kUserCheckFrames) {
    s_user_check_counter = 0;
    if (foreground_user() != s_session.user)
      lock_session();
  }

  if (s_goal == Goal::None)
    return;
  if (s_chain_frames > 0) {
    if (--s_chain_frames == 0)
      open_prompt();
    return;
  }
  bool confirmed = false;
  std::string typed;
  if (SystemDialogs::PollPrompt(s_token, &confirmed, &typed))
    handle_answer(confirmed, typed);
  else if (!SystemDialogs::PromptPending(s_token))
    s_goal = Goal::None;
}

}
