/* Copyright (C) 2025 OnionHEN / LightningMods */

#include "daemon_ops.hpp"
#include "globalconf.hpp"

#include <aniketos/ipc_client.hpp>
#include <aniketos/notify_i18n.h>
#include <aniketos/settings.hpp>

#include <unistd.h>

extern "C" int sceSystemServiceParamGetInt(int param_id, int *value);

namespace {

constexpr useconds_t kLanguagePollUs = 5u * 1000u * 1000u;

}

void *system_language_poll_thread(void *args) noexcept {
  (void)args;

  int pushed_language = -1;

  while (!g_stack_shutting_down.load(std::memory_order_acquire)) {
    usleep(kLanguagePollUs);

    int system_language = 0;
    if (sceSystemServiceParamGetInt(1, &system_language) < 0 ||
        system_language < 0)
      continue;

    if (system_language == pushed_language)
      continue;

    const aniketos::Settings settings = g_settings.snapshot();
    aniketos_notify_apply_ui_language(settings.ui_lang, system_language);
    if (!IPC_Client::getInstance(true).SetSystemLanguage(system_language))
      continue;

    pushed_language = system_language;
  }

  return nullptr;
}
