/* Copyright (C) 2025 OnionHEN / LightningMods

This program is free software; you can redistribute it and/or modify it
under the terms of the GNU General Public License as published by the
Free Software Foundation; either version 3, or (at your option) any
later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program; see the file COPYING. If not, see
<http://www.gnu.org/licenses/>.
*/

#include "bootstrap_assets.h"
#include "bootstrap_config.h"
#include "bootstrap_filesystem.h"
#include "bootstrap_migration.h"
#include "bootstrap_notify.h"
#include "bootstrap_runtime.h"
#include "bootstrap_safety.h"
#include "launch_pipeline.h"
#include "payload_autostart.h"
#include <aniketos/ready.h>

#include <aniketos/conflict.h>
#include <aniketos/proc_query.h>
#include <elfldr_remote.h>
#include <msg.hpp>
#include <cstdio>
#include <unistd.h>

extern "C" int sceSystemServiceGetAppIdOfRunningBigApp(void);

namespace {

void wait_toolbox_ready() {
  constexpr int kWaitMs = 45 * 1000;
  bootstrap_step("toolbox wait");
  const pid_t shellui = aniketos_find_pid("SceShellUI");
  if (shellui > 1) {
    (void)aniketos_ready_wait_pid(ANIKETOS_READY_TOOLBOX, shellui, kWaitMs,
                                  20);
  } else {
    (void)aniketos_ready_wait(ANIKETOS_READY_TOOLBOX, kWaitMs, 20);
  }
}

bool unload_stale_stack() {
  constexpr unsigned kShellUiSettleSeconds = 65;
  const pid_t shellui = aniketos_find_pid("SceShellUI");
  if (shellui <= 1 ||
      aniketos_ready_matches_pid(ANIKETOS_READY_TOOLBOX, shellui) ||
      sceSystemServiceGetAppIdOfRunningBigApp() >= 0)
    return false;

  char claim[64];
  snprintf(claim, sizeof(claim), ANIKETOS_READY_TOOLBOX_CLAIM_FMT,
           (int)shellui);
  if (aniketos_ready_is_set(claim))
    return false;

  if (aniketos_ready_matches_pid(ANIKETOS_READY_TOOLBOX_LOADING, shellui) &&
      aniketos_ready_wait_pid(ANIKETOS_READY_TOOLBOX, shellui, 45 * 1000,
                              20))
    return false;
  bootstrap_notify("notify.boot.reload_stale");
  const uint32_t frame[2] = {ANIKETOS_CTRL_TCP_MAGIC,
                             ANIKETOS_CTRL_TCP_CMD_SHUTDOWN};
  if (!elfldr_remote_send_bytes_to(
          ANIKETOS_CTRL_TCP_PORT,
          reinterpret_cast<const uint8_t *>(frame), sizeof(frame)))
    return false;
  for (int ms = 0; ms < 15000 && bootstrap_stack_running(); ms += 20)
    usleep(20 * 1000);
  if (bootstrap_stack_running()) {
    bootstrap_notify("notify.boot.stale_stuck");
    return false;
  }
  for (unsigned left = kShellUiSettleSeconds; left;)
    left = sleep(left);

  snprintf(claim, sizeof(claim), ANIKETOS_READY_TOOLBOX_CLAIM_FMT,
           (int)aniketos_find_pid("SceShellUI"));
  aniketos_ready_clear(claim);
  return true;
}

}

int main(void) {
  BootstrapConfig config{};
  if (!bootstrap_config_load(&config))
    return -1;

  if (!bootstrap_runtime_prepare())
    return -1;

  const pid_t shellui_now = aniketos_find_pid("SceShellUI");
  (void)aniketos_ready_clear_stale_claims(shellui_now > 1 ? shellui_now : 0);

  if (!bootstrap_safety_lock())
    return 0;

  const char *conflict = aniketos_conflict_detect();
  if (conflict) {
    bootstrap_notify("notify.boot.conflict", conflict);
    return 0;
  }

  if (bootstrap_stack_running() && !unload_stale_stack()) {
    bootstrap_notify("notify.boot.conflict", ANIKETOS_DIST_NAME);
    return 0;
  }

  const aniketos_boot_level level = bootstrap_safety_begin(config.firmware_text);

  if (level == ANIKETOS_BOOT_NORMAL)
    bootstrap_migrate_legacy_data();
  bootstrap_filesystem_create_directories();
  if (!bootstrap_filesystem_mount_system()) {
    aniketos_boot_guard_mark_ended(ANIKETOS_BOOT_STATE_PATH);
    return -1;
  }

  const bool icon_ready = bootstrap_assets_write();
  bootstrap_notify_welcome();
  bootstrap_safety_flush(icon_ready);

  bootstrap_filesystem_disable_updates();

  const BootstrapLaunchPlan plan = {
      .kstuff_autoload = config.kstuff_autoload && level < ANIKETOS_BOOT_MINIMAL,
      .kstuff_user_override = level == ANIKETOS_BOOT_NORMAL,
      .launch_daemon = level < ANIKETOS_BOOT_RECOVERY,
  };
  const int launch_result =
      bootstrap_launch_services(config.firmware_version, &plan);
  if (launch_result != 0) {
    aniketos_boot_guard_mark_ended(ANIKETOS_BOOT_STATE_PATH);
    return launch_result;
  }

  if (level == ANIKETOS_BOOT_NORMAL) {
    wait_toolbox_ready();
    bootstrap_payload_autostart(config.payload_autostart_enabled);
  }

  bootstrap_step("done");
  aniketos_ready_signal(ANIKETOS_FLAG_BOOTSTRAP_DONE);
  return 0;
}
