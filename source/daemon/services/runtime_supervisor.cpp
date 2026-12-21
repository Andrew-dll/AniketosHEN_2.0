/* Copyright (C) 2026 OnionHEN / LightningMods */

#include "daemon_ops.hpp"

#include <elfldr_remote.h>
#include <aniketos/notify.h>
#include <aniketos/proc_query.h>
#include <aniketos/ready.h>
#include <aniketos/system_tmp.h>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <climits>
#include <csignal>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <time.h>
#include <unistd.h>

extern "C" {
extern uint8_t util_elf_start[];
extern const unsigned int util_elf_size;
extern uint8_t aniketos_elfldr_elf_start[];
extern const unsigned int aniketos_elfldr_elf_size;
int sceKernelGetProcessName(int pid, char *name);
}

namespace {

constexpr int kLoaderFailureThreshold = 2;
constexpr int kLoaderReadyWaitMs = 10000;
constexpr int kUtilReadyWaitMs = 15000;
constexpr uint64_t kLoaderBusyGraceSeconds = 150;
constexpr int kPollIntervalMs = 200;
constexpr useconds_t kPollIntervalUs = kPollIntervalMs * 1000;
constexpr int kExitPollIntervalMs = 100;
constexpr useconds_t kExitPollIntervalUs = kExitPollIntervalMs * 1000;
constexpr unsigned kHealthySleepSeconds = 10;
constexpr unsigned kMaxBackoffSeconds = 30;
constexpr unsigned kBackoffStepSeconds = 5;
constexpr const char *kLoaderProcessName = "onion_elfldr.elf";
constexpr const char *kUtilProcessName = "onion_util.elf";

enum class RecoveryResult {
  Ready,
  Busy,
  Failed,
};

struct SupervisorState {
  int loader_check_failures = 0;
  int loader_recovery_failures = 0;
  int util_recovery_failures = 0;
  bool loader_outage_notified = false;
  bool util_outage_notified = false;
  uint64_t loader_busy_since = 0;
};

pid_t read_pid_marker(const char *path) {
  const int fd = open(path, O_RDONLY);
  if (fd < 0)
    return -1;

  char buffer[32] = {};
  const ssize_t length = read(fd, buffer, sizeof(buffer) - 1);
  close(fd);
  if (length <= 0)
    return -1;

  char *end = nullptr;
  errno = 0;
  const long value = std::strtol(buffer, &end, 10);
  if (errno != 0 || end == buffer || value <= 1 || value > INT_MAX ||
      *end != '\0') {
    return -1;
  }
  return static_cast<pid_t>(value);
}

uint64_t monotonic_seconds() {
  struct timespec now = {};
  if (clock_gettime(CLOCK_MONOTONIC, &now) != 0)
    return 0;
  return static_cast<uint64_t>(now.tv_sec);
}

bool process_has_name(pid_t pid, const char *expected) {
  if (pid <= 1 || !aniketos_proc_is_alive(pid))
    return false;
  char name[32] = {};
  return sceKernelGetProcessName(pid, name) == 0 &&
         std::strcmp(name, expected) == 0;
}

pid_t owned_ready_process_pid(const char *ready_name,
                              const char *expected_process_name) {
  pid_t pid = -1;
  if (aniketos_ready_read_pid(ready_name, &pid) &&
      process_has_name(pid, expected_process_name)) {
    return pid;
  }
  aniketos_ready_clear(ready_name);
  return -1;
}

pid_t private_loader_pid() {
  const pid_t recorded = read_pid_marker(ANIKETOS_SYSTEM_TMP_ELFLDR_STATE);
  if (process_has_name(recorded, kLoaderProcessName))
    return recorded;
  if (recorded > 1)
    (void)unlink(ANIKETOS_SYSTEM_TMP_ELFLDR_STATE);
  return -1;
}

pid_t private_loader_busy_pid(pid_t loader_pid) {
  const pid_t busy_pid = read_pid_marker(ANIKETOS_SYSTEM_TMP_ELFLDR_BUSY);
  if (busy_pid <= 1)
    return -1;
  if (!process_has_name(busy_pid, kLoaderProcessName)) {
    (void)unlink(ANIKETOS_SYSTEM_TMP_ELFLDR_BUSY);
    return -1;
  }
  return loader_pid <= 1 || busy_pid == loader_pid ? busy_pid : -1;
}

bool wait_process_exit(pid_t pid, int timeout_ms) {
  for (int waited = 0; waited < timeout_ms; waited += kExitPollIntervalMs) {
    if (!aniketos_proc_is_alive(pid))
      return true;
    usleep(kExitPollIntervalUs);
  }
  return !aniketos_proc_is_alive(pid);
}

template <typename Ready>
bool wait_for_ready(int timeout_ms, Ready ready) {
  int waited = 0;
  for (;;) {
    if (g_stack_shutting_down.load(std::memory_order_acquire))
      return false;
    if (ready())
      return true;
    if (waited >= timeout_ms)
      return false;
    usleep(kPollIntervalUs);
    waited += kPollIntervalMs;
  }
}

bool private_loader_ready() {
  return elfldr_remote_aniketos_available() && private_loader_pid() > 1;
}

bool wait_private_loader_ready(int timeout_ms) {
  return wait_for_ready(timeout_ms, [] { return private_loader_ready(); });
}

RecoveryResult recover_private_loader(bool force_busy_loader_recovery) {
  if (elfldr_remote_aniketos_available())
    return RecoveryResult::Ready;

  const pid_t old_pid = private_loader_pid();
  const pid_t busy_pid = private_loader_busy_pid(old_pid);
  if (busy_pid > 1 && !force_busy_loader_recovery)
    return RecoveryResult::Busy;

  const pid_t kill_pid = old_pid > 1 ? old_pid : busy_pid;
  if (kill_pid > 1) {
    if (kill(kill_pid, SIGKILL) != 0 && errno != ESRCH)
      return RecoveryResult::Failed;
    if (!wait_process_exit(kill_pid, 3000))
      return RecoveryResult::Failed;
  }

  (void)unlink(ANIKETOS_SYSTEM_TMP_ELFLDR_STATE);
  (void)unlink(ANIKETOS_SYSTEM_TMP_ELFLDR_BUSY);

  if (!elfldr_remote_available())
    return RecoveryResult::Failed;

  if (!elfldr_remote_send_bytes_to(ELFLDR_REMOTE_PORT,
                                   aniketos_elfldr_elf_start,
                                   aniketos_elfldr_elf_size)) {
    return RecoveryResult::Failed;
  }

  return wait_private_loader_ready(kLoaderReadyWaitMs) ? RecoveryResult::Ready
                                                       : RecoveryResult::Failed;
}

bool util_running() {
  return owned_ready_process_pid(ANIKETOS_READY_UTIL, kUtilProcessName) > 1;
}

bool restart_util_via_private_loader() {
  if (!elfldr_remote_aniketos_available())
    return false;

  aniketos_ready_clear(ANIKETOS_READY_UTIL);
  if (!elfldr_remote_send_bytes_to(ANIKETOS_ELFLDR_PORT, util_elf_start,
                                   util_elf_size)) {
    return false;
  }
  return wait_for_ready(kUtilReadyWaitMs, util_running);
}

unsigned recovery_backoff(int failures) {
  const unsigned failure_count = static_cast<unsigned>(std::max(failures, 1));
  return std::min(failure_count, kMaxBackoffSeconds / kBackoffStepSeconds) *
         kBackoffStepSeconds;
}

bool supervise_loader(SupervisorState &state) {
  if (elfldr_remote_aniketos_available()) {
    state.loader_check_failures = 0;
    state.loader_recovery_failures = 0;
    state.loader_outage_notified = false;
    state.loader_busy_since = 0;
    return false;
  }

  const pid_t loader_pid = private_loader_pid();
  const bool busy = private_loader_busy_pid(loader_pid) > 1;
  bool busy_timed_out = false;
  if (busy) {
    const uint64_t now = monotonic_seconds();
    if (state.loader_busy_since == 0)
      state.loader_busy_since = now;
    busy_timed_out =
        state.loader_busy_since != 0 && now >= state.loader_busy_since &&
        now - state.loader_busy_since >= kLoaderBusyGraceSeconds;
  } else {
    state.loader_busy_since = 0;
  }

  if (busy && !busy_timed_out) {
    state.loader_check_failures = 0;
    sleep(1);
    return true;
  }

  if (++state.loader_check_failures < kLoaderFailureThreshold) {
    sleep(1);
    return true;
  }

  if (!state.loader_outage_notified) {
    aniketos_notify(true, "notify.loader.recovering");
    state.loader_outage_notified = true;
  }

  const RecoveryResult recovered = recover_private_loader(busy_timed_out);
  if (recovered == RecoveryResult::Ready) {
    aniketos_notify(true, "notify.loader.recovered");
    state.loader_check_failures = 0;
    state.loader_recovery_failures = 0;
    state.loader_outage_notified = false;
    state.loader_busy_since = 0;
    return false;
  }
  if (recovered == RecoveryResult::Busy) {
    state.loader_check_failures = 0;
    sleep(1);
    return true;
  }
  ++state.loader_recovery_failures;
  if (state.loader_recovery_failures == 3)
    aniketos_notify(true, "notify.loader.recover_failed");
  sleep(recovery_backoff(state.loader_recovery_failures));
  return true;
}

bool supervise_util(SupervisorState &state) {
  if (util_running()) {
    state.util_recovery_failures = 0;
    state.util_outage_notified = false;
    return false;
  }

  if (!state.util_outage_notified) {
    aniketos_notify(true, "notify.util.restarting");
    state.util_outage_notified = true;
  }

  if (restart_util_via_private_loader()) {
    aniketos_notify(true, "notify.util.restarted");
    state.util_recovery_failures = 0;
    state.util_outage_notified = false;
    return false;
  }

  ++state.util_recovery_failures;
  if (state.util_recovery_failures == 3)
    aniketos_notify(true, "notify.util.restart_failed");
  sleep(recovery_backoff(state.util_recovery_failures));
  return true;
}

}

pid_t runtime_owned_util_pid() {
  return owned_ready_process_pid(ANIKETOS_READY_UTIL, kUtilProcessName);
}

pid_t runtime_owned_private_loader_pid() { return private_loader_pid(); }

void *runtime_supervisor_thread(void *) noexcept {
  SupervisorState state;
  while (!g_stack_shutting_down.load(std::memory_order_acquire)) {
    if (supervise_loader(state))
      continue;
    if (supervise_util(state))
      continue;
    sleep(kHealthySleepSeconds);
  }
  return nullptr;
}
