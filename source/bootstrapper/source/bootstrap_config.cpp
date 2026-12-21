/* Copyright (C) 2026 OnionHEN / LightningMods */

#include "bootstrap_config.h"

#include <aniketos/notify.h>
#include <aniketos/settings.hpp>

#include <cstddef>
#include <cstdint>
#include <cstdio>

namespace {

constexpr int kSystemServiceParamIdLanguage = 1;
constexpr int kDefaultSystemLanguage = 1;

struct OrbisKernelSwVersion {
  uint64_t pad0;
  char version_str[0x1C];
  uint32_t version;
  uint64_t pad1;
};

struct OrbisNotificationRequest;

extern "C" {
int sceKernelSendNotificationRequest(int32_t device,
                                     OrbisNotificationRequest *request,
                                     size_t size, int32_t blocking);
int sceNotificationSend(int32_t user_id, bool is_logged, const char *payload);
int sceSystemServiceParamGetInt(int param_id, int *value);
int sceKernelGetProsperoSystemSwVersion(OrbisKernelSwVersion *version);
}

}

bool bootstrap_config_load(BootstrapConfig *config) {
  if (!config)
    return false;

  aniketos_notify_set_send(reinterpret_cast<aniketos_notify_send_fn>(
      sceKernelSendNotificationRequest));
  aniketos_notify_set_rich_send(reinterpret_cast<aniketos_notify_rich_send_fn>(
      sceNotificationSend));
  aniketos_notify_set_toast_user(bootstrap_foreground_user);

  aniketos::Settings settings{};
  (void)aniketos::settings_load(&settings);

  int system_language = kDefaultSystemLanguage;
  if (settings.ui_lang == aniketos::kUiLanguageSystem)
    (void)sceSystemServiceParamGetInt(kSystemServiceParamIdLanguage,
                                      &system_language);
  aniketos_notify_apply_ui_language(settings.ui_lang, system_language);

  OrbisKernelSwVersion version{};
  if (sceKernelGetProsperoSystemSwVersion(&version) != 0)
    return false;

  config->firmware_version = version.version;
  std::snprintf(config->firmware_text, sizeof(config->firmware_text),
                "%x.%02x", (version.version >> 24) & 0xffu,
                (version.version >> 16) & 0xffu);
  config->kstuff_autoload = settings.kstuff_autoload;
  config->payload_autostart_enabled = settings.payload_autostart_enabled;
  return true;
}
