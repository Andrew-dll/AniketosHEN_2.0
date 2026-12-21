/* Copyright (C) 2025 OnionHEN / LightningMods */

#include "util_toolbox.h"

#include <aniketos/ipc_client.hpp>
#include <aniketos/platform.h>
#include <aniketos/ready.h>
#include <msg.hpp>

#include <unistd.h>

namespace {

constexpr int kReadyTimeoutSeconds = 20;

bool daemon_available() {
  return aniketos_ready_is_set(ANIKETOS_READY_DAEMON) ||
         if_exists(CRIT_IPC_SOC);
}

}

bool enable_toolbox() {
  for (int waited = 0; waited <= kReadyTimeoutSeconds; ++waited) {
    if (daemon_available()) {
      return IPC_Client::getInstance(false).EnableToolbox();
    }
    if (waited == kReadyTimeoutSeconds) {
      break;
    }
    sleep(1);
  }
  aniketos_notify(true, "notify.toolbox.load_failed");
  return false;
}

bool toolbox_reinject() {
  const bool enabled = enable_toolbox();
  if (!enabled) {
    aniketos_notify(true, "notify.toolbox.inject_failed");
  }
  return enabled;
}
