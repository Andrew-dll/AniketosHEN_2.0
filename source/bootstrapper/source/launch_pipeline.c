/* Copyright (C) 2026 OnionHEN / LightningMods */

#include <aniketos/distribution.h>
#include "launch_pipeline.h"

#include "bootstrap_notify.h"
#include "bootstrap_safety.h"
#include "kstuff_probe.h"

#include <elfldr_remote.h>
#include <aniketos/payload.h>
#include <aniketos/platform.h>
#include <aniketos/proc_query.h>
#include <aniketos/ready.h>

#include <signal.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

extern uint8_t daemon_start[];
extern const unsigned int daemon_size;
extern uint8_t util_start[];
extern const unsigned int util_size;
extern uint8_t aniketos_elfldr_start[];
extern const unsigned int aniketos_elfldr_size;
extern uint8_t kstuff_start[];
extern const unsigned int kstuff_size;
extern uint8_t kstuff_14xx_start[];
extern const unsigned int kstuff_14xx_size;

int sceKernelGetProcessName(int pid, char *name);

static pid_t owned_service_pid(const char *ready_name,
                               const char *expected_process_name) {
  pid_t pid = -1;
  if (!aniketos_ready_read_pid(ready_name, &pid) || pid <= 1)
    return -1;

  char process_name[32] = {0};
  if (!aniketos_proc_is_alive(pid) ||
      sceKernelGetProcessName(pid, process_name) != 0 ||
      strcmp(process_name, expected_process_name) != 0) {
    return -1;
  }
  return pid;
}

bool bootstrap_stack_running(void) {
  return owned_service_pid(ANIKETOS_READY_DAEMON, "onion_daemon.elf") > 0 ||
         aniketos_find_pid("onion_daemon.elf") > 1;
}

static void stop_owned_service(const char *ready_name,
                               const char *expected_process_name) {
  const pid_t pid = owned_service_pid(ready_name, expected_process_name);
  if (pid > 0)
    (void)kill(pid, SIGKILL);
  aniketos_ready_clear(ready_name);
}

static bool wait_aniketos_loader(int timeout_ms) {
  const int poll_ms = 10;
  for (int waited = 0; waited < timeout_ms; waited += poll_ms) {
    if (elfldr_remote_aniketos_available())
      return true;
    usleep((useconds_t)poll_ms * 1000);
  }
  return false;
}

static bool ensure_private_loader(void) {
  if (elfldr_remote_aniketos_available())
    return true;

  if (!elfldr_remote_send_bytes_to(ELFLDR_REMOTE_PORT, aniketos_elfldr_start,
                                   aniketos_elfldr_size))
    return false;

  return wait_aniketos_loader(10000);
}

static bool launch_blob(const uint8_t *elf, size_t size,
                        const char *wait_name) {
  if (!elfldr_remote_send_bytes_to(ANIKETOS_ELFLDR_PORT, elf, size))
    return false;

  for (int waited = 0; waited < 30000; waited += 10) {
    if (aniketos_find_pid_substr(wait_name) > 0)
      return true;
    usleep(10 * 1000);
  }
  return false;
}

static void prepare_service_markers(void) {
  stop_owned_service(ANIKETOS_READY_DAEMON, "onion_daemon.elf");
  stop_owned_service(ANIKETOS_READY_UTIL, "onion_util.elf");
  aniketos_ready_clear(ANIKETOS_READY_KSTUFF);
  aniketos_ready_clear(ANIKETOS_FLAG_UTIL_BOOTED);
  aniketos_ready_clear(ANIKETOS_FLAG_FPS_OVERLAY);
  aniketos_ready_clear(ANIKETOS_FLAG_BOOTSTRAP_DONE);
}

static bool launch_util(void) {
  bootstrap_step("util");
  if (!launch_blob(util_start, util_size, "onion_util.elf")) {
    bootstrap_notify("notify.elfldr.launch_util");
    return false;
  }
  (void)aniketos_ready_wait(ANIKETOS_READY_UTIL, 15000, 20);
  return true;
}

static bool launch_kstuff(uint32_t firmware_version, bool autoload,
                          bool user_override) {
  if (firmware_version >= 0x3000000 && kstuff_already_running()) {
    bootstrap_step("kstuff skipped: already running");
    aniketos_ready_signal(ANIKETOS_READY_KSTUFF);
    return true;
  }
  if (if_exists("/mnt/usb0/no_kstuff") ||
      if_exists(ANIKETOS_DIST_DATA_ROOT "/no_kstuff") || !autoload ||
      firmware_version < 0x3000000) {
    aniketos_ready_signal(ANIKETOS_READY_KSTUFF);
    return false;
  }

  if (bootstrap_kstuff_too_new(firmware_version)) {
    aniketos_ready_signal(ANIKETOS_READY_KSTUFF);
    return false;
  }

  // The two built-in files are not interchangeable and neither checks the
  // firmware. A kstuff.elf in the data folder is for 13.60 and below too.
  const bool fw_14xx = firmware_version >= 0x14000000;
  uint8_t *override_elf = NULL;
  size_t override_size = 0;
  if (!fw_14xx && user_override &&
      if_exists(ANIKETOS_DIST_DATA_ROOT "/kstuff.elf")) {
    override_elf = aniketos_payload_read_file(
        ANIKETOS_DIST_DATA_ROOT "/kstuff.elf", &override_size);
    if (!override_elf) {
      bootstrap_notify("notify.kstuff.load_failed");
      return false;
    }
  }

  bootstrap_step("kstuff load (%s)", override_elf ? "kstuff.elf" : "built-in");
  const uint8_t *builtin = fw_14xx ? kstuff_14xx_start : kstuff_start;
  const size_t builtin_size = fw_14xx ? kstuff_14xx_size : kstuff_size;
  const uint8_t *elf = override_elf ? override_elf : builtin;
  const size_t size = override_elf ? override_size : builtin_size;
  const bool sent = launch_blob(elf, size, "kstuff.elf");
  free(override_elf);
  if (!sent) {
    bootstrap_notify("notify.kstuff.load_elfldr_failed");
    return false;
  }

  for (int waited = 0; waited <= 15000; waited += 20) {
    if (kstuff_already_running()) {
      aniketos_ready_signal(ANIKETOS_READY_KSTUFF);
      return true;
    }
    usleep(20 * 1000);
  }
  bootstrap_notify("notify.kstuff.load_failed");
  return false;
}

static bool launch_daemon(void) {
  bootstrap_step("daemon");
  if (!launch_blob(daemon_start, daemon_size, "onion_daemon.elf")) {
    bootstrap_notify("notify.elfldr.launch_daemon");
    return false;
  }
  (void)aniketos_ready_wait(ANIKETOS_READY_DAEMON, 20000, 20);
  return true;
}

int bootstrap_launch_services(uint32_t firmware_version,
                              const BootstrapLaunchPlan *plan) {
  const BootstrapLaunchPlan normal = {true, true, true};
  if (!plan)
    plan = &normal;
  if (!elfldr_remote_available()) {
    bootstrap_notify("notify.elfldr.need_9021");
    return -2;
  }

  if (!ensure_private_loader())
    return -2;

  prepare_service_markers();
  if (!launch_util())
    return -2;
  launch_kstuff(firmware_version, plan->kstuff_autoload,
                plan->kstuff_user_override);
  if (!plan->launch_daemon)
    return 0;
  return launch_daemon() ? 0 : -2;
}
