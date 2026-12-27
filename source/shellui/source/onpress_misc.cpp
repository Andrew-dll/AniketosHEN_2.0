/* Copyright (C) 2025 OnionHEN / LightningMods */
#include <aniketos/distribution.h>
#include <aniketos/fs.h>
#include "onpress.hpp"
#include "account_activator.h"
#include "np_signin.hpp"
#include "progress_dialog.hpp"
#include "onion_cjson.hpp"

#include <unistd.h>

namespace {

OnPressResult handle_download_cheats(OnPressContext &ctx) {
  ctx.dirty = false;
  std::string reply;
  if (!IPC_Client::getInstance(true).DownloadCheats(nullptr, nullptr, reply)) {
    notify("notify.cheats.sync.error", "ipc");
    return OnPressResult::Consumed;
  }

  onion_cjson::Root response(reply);
  const cJSON *root = response.get();
  const char *state = root && cJSON_IsObject(root)
                          ? onion_cjson::string_item(root, "state")
                          : nullptr;
  if (!state) {
    notify("notify.cheats.sync.error", "ipc_response");
    return OnPressResult::Consumed;
  }

  const int task_id = onion_cjson::int_item(root, "task_id", 0);
  cheat_progress_show(task_id > 0 ? static_cast<uint32_t>(task_id) : 0);
  if (!cheat_progress_open_page())
    notify("notify.cheats.sync.error", "navigation");
  return OnPressResult::Consumed;
}

void set_account_field(OnPressContext &ctx, const std::string &value) {
  if (!ctx.element || !set_value_method || !mono_string_new)
    return;
  MonoDomain *domain = mono_domain_get ? mono_domain_get() : nullptr;
  if (!domain)
    domain = Root_Domain;
  if (!domain)
    return;
  MonoString *text = mono_string_new(domain, value.c_str());
  if (!text)
    return;
  void *args[] = {text};
  MonoObject *exception = nullptr;
  mono_runtime_invoke(set_value_method, ctx.element, args, &exception);
}

OnPressResult handle_account_override(OnPressContext &ctx) {
  uint64_t parsed = 0;
  std::string canonical;
  if (!ctx.value.empty()) {
    if (!ParseAccountID(ctx.value, parsed)) {
      set_account_field(ctx, g_settings.account_override_id);
      notify("notify.account.id_invalid");
      return OnPressResult::EarlyReturn;
    }
    canonical = FormatAccountID(parsed);
  }
  if (canonical == g_settings.account_override_id) {
    if (ctx.value != canonical)
      set_account_field(ctx, canonical);
    return OnPressResult::EarlyReturn;
  }
  g_settings.account_override_id = canonical;
  set_account_field(ctx, canonical);
  return OnPressResult::Handled;
}

OnPressResult handle_activate_account(OnPressContext &ctx) {
  ctx.dirty = false;
  Activator activator(true);
  if (!activator.Valid()) {
    notify("notify.account.invalid");
    return OnPressResult::Consumed;
  }

  uint64_t requested = 0;
  const bool has_override =
      !g_settings.account_override_id.empty() &&
      ParseAccountID(g_settings.account_override_id, requested);
  if (!g_settings.account_override_id.empty() && !has_override) {
    notify("notify.account.id_invalid");
    return OnPressResult::Consumed;
  }

  bool activated_now = false;
  if (has_override) {
    if (activator.currentUser.accountID != requested) {
      if (!activator.Activate(requested)) {
        notify("notify.account.failed");
        return OnPressResult::Consumed;
      }
      activated_now = true;
    }
  } else {
    if (activator.IsNotActivated()) {
      if (!activator.Activate()) {
        notify("notify.account.failed");
        return OnPressResult::Consumed;
      }
      activated_now = true;
    }
  }

  const bool had_np_signin =
      np_signin::IsPresent(activator.currentUser.userId);
  if (!np_signin::Apply(
          activator.currentUser.userId, activator.currentUser.Username,
          activator.currentUser.accountID,
          static_cast<uint32_t>(activator.currentUser.account_number))) {
    notify("notify.account.failed");
    return OnPressResult::Consumed;
  }

  if (activated_now || !had_np_signin)
    notify("notify.account.activated");
  else
    notify("notify.account.already");
  return OnPressResult::Consumed;
}

const OnPressExactEntry kRootExact[] = {
    {"id_download_cheats", handle_download_cheats},
};

const OnPressExactEntry kAccountExact[] = {
    {"id_account_override", handle_account_override},
    {"id_activate_account", handle_activate_account},
};

}

OnPressResult onpress_kstuff_autoload(OnPressContext &ctx) {
  const bool enabled = value_as_int(ctx);
  if (enabled == g_settings.kstuff_autoload)
    return OnPressResult::EarlyReturn;

  g_settings.kstuff_autoload = enabled;
  if (enabled) {
    unlink(ANIKETOS_DIST_USER_DATA_ROOT "/no_kstuff");
    unlink(ANIKETOS_DIST_DATA_ROOT "/no_kstuff");
    notify("notify.kstuff.next_boot_on");
  } else {
    touch_file(ANIKETOS_DIST_USER_DATA_ROOT "/no_kstuff");
    touch_file(ANIKETOS_DIST_DATA_ROOT "/no_kstuff");
    notify("notify.kstuff.next_boot_off");
  }
  return OnPressResult::Handled;
}

OnPressResult onpress_delete_kstuff(OnPressContext &ctx) {
  ctx.dirty = false;
  unlink(ANIKETOS_DIST_USER_DATA_ROOT "/kstuff.elf");
  unlink(ANIKETOS_DIST_DATA_ROOT "/kstuff.elf");
  notify("notify.kstuff.deleted");
  return OnPressResult::Handled;
}

const OnPressExactEntry *onpress_misc_root_exact(size_t *count) {
  *count = sizeof(kRootExact) / sizeof(kRootExact[0]);
  return kRootExact;
}

const OnPressExactEntry *onpress_account_exact(size_t *count) {
  *count = sizeof(kAccountExact) / sizeof(kAccountExact[0]);
  return kAccountExact;
}
