/* Copyright (C) 2025 OnionHEN / LightningMods

This program is free software; you can redistribute it and/or modify it
under the terms of the GNU General Public License as published by the
Free Software Foundation; either version 3, or (at your option) any
later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program; see the file COPYING. If not, see
<http://www.gnu.org/licenses/>.  */

#include <aniketos/distribution.h>
#include "bt_audio/service.hpp"
#include "cheats/cheat_service.hpp"
#include "connect/presence.hpp"
#include "connect_server.hpp"
#include "report_sender.hpp"
#include "update/update_service.hpp"
#include "util_language.h"
#include "util_toolbox.h"
#include "x5guard_dns_service.hpp"
#include <aniketos/platform.h>
#include <aniketos/ready.h>
#include <aniketos/settings.hpp>
#include <aniketos/ucred.h>
extern "C" {
#include "common_utils.h"
#include "faulthandler.h"
#include <ps5/payload.h>
}
#include <cstdint>
#include <cstdlib>
#include <pthread.h>
#include <sys/syscall.h>
#include <unistd.h>

aniketos::SettingsStore g_settings;
void start_ip_thread(void);
void *IPC_loop(void *args);

jmp_buf g_catch_buf;
uintptr_t kernel_base = 0;
void *__stack_chk_guard = (void *)0xdeadbeef;

static void cleanup(void) {
  aniketos_notify(true, "notify.util.crash_recovering");
  exit(1);
}

bool LoadSettings() {
  aniketos::Settings settings{};
  (void)aniketos::settings_load(&settings);

  g_settings.store(settings);
  util_apply_ui_language(settings.ui_lang);

  web::presence_apply(settings.discord_presence_enabled,
                      settings.discord_presence_show,
                      settings.discord_presence_hidden);

  connect_server_apply(settings.connect_server_enabled,
                       settings.connect_server_port,
                       settings.connect_server_pin,
                       settings.connect_server_trust_all,
                       settings.connect_server_hostname,
                       settings.connect_server_device_days);

  x5guard_dns_apply(settings.x5guard_dns);

  bt_audio::apply(settings.bt_audio_enabled, settings.bt_audio_adapter);

  return true;
}

int main() {
  (void)syscall(SYS_thr_set_name, -1, "onion_util.elf");

  pthread_t ipc_server = 0;

  sceNetCtlInit();
  sceUserServiceInitialize(nullptr);

  aniketos_notify_set_send(
      reinterpret_cast<aniketos_notify_send_fn>(sceKernelSendNotificationRequest));

  if (setjmp(g_catch_buf) != 0)
    aniketos_notify(true, "notify.crash.resolved");

  fault_handler_init(cleanup);

  payload_args_t *args = payload_get_args();
  kernel_base = args->kdata_base_addr;

  (void)util_refresh_system_language();

  set_ucred_to_ptrace();

  report_collect_previous_session();
  unlink(ANIKETOS_DIST_UTIL_CRASH_LOG_PATH);

  LoadSettings();

  start_ip_thread();
  pthread_create(&ipc_server, nullptr, IPC_loop, nullptr);

  aniketos_ready_signal_pid(ANIKETOS_READY_UTIL, getpid());

  if (aniketos_ready_is_set(ANIKETOS_FLAG_UTIL_BOOTED))
    toolbox_reinject();

  aniketos_ready_signal(ANIKETOS_FLAG_UTIL_BOOTED);

  report_sender_start();

  aniketos::update::start_boot_check();

  aniketos::cheats::CheatService::instance().ensureDir();

  for (;;)
    pause();
}
