/* Copyright (C) 2025 OnionHEN / LightningMods */

#include "daemon_power_state.hpp"

#include <cstdint>
#include <mutex>
#include <unistd.h>

extern "C" {
int sceKernelOpenEventFlag(intptr_t *event_flag, const char *name);
int sceKernelPollEventFlag(intptr_t event_flag, uint64_t bits,
                           unsigned int wait_mode, uint64_t *result);
int sceKernelCloseEventFlag(intptr_t event_flag);
int sceKernelWaitEventFlag(intptr_t event_flag, uint64_t bits,
                           unsigned int wait_mode, uint64_t *result,
                           unsigned int *timeout_us);
}

namespace {

constexpr unsigned int kWaitModeOr = 2;
constexpr uint64_t kStateMask = 0xffff;
constexpr unsigned int kStateSuspendOnGoing = 300;
constexpr unsigned int kStateMainOnStandby = 500;
constexpr unsigned int kStateWorking = 1000;

std::mutex g_power_state_mutex;
intptr_t g_state_event_flag = -1;
unsigned int g_state_waiters = 0;

bool ensure_event_flag_locked() {
  if (g_state_event_flag >= 0)
    return true;

  const int rc = sceKernelOpenEventFlag(&g_state_event_flag,
                                        "SceSystemStateMgrInfo");
  if (rc < 0) {
    g_state_event_flag = -1;
    return false;
  }
  return true;
}

bool poll_event_flag_locked(uint64_t *pattern) {
  if (!ensure_event_flag_locked())
    return false;

  const int rc = sceKernelPollEventFlag(g_state_event_flag, UINT64_MAX,
                                        kWaitModeOr, pattern);
  if (rc < 0) {
    if (g_state_waiters == 0) {
      (void)sceKernelCloseEventFlag(g_state_event_flag);
      g_state_event_flag = -1;
    }
    return false;
  }
  return true;
}

DaemonPowerState state_from_pattern(uint64_t pattern) {
  switch (static_cast<unsigned int>(pattern & kStateMask)) {
  case kStateWorking:
    return DaemonPowerState::Working;
  case kStateMainOnStandby:
    return DaemonPowerState::MainOnStandby;
  case kStateSuspendOnGoing:
    return DaemonPowerState::SuspendOnGoing;
  default:
    return DaemonPowerState::Unknown;
  }
}

DaemonPowerState read_power_state_locked() {
  uint64_t pattern = 0;
  if (!poll_event_flag_locked(&pattern))
    return DaemonPowerState::Unknown;
  return state_from_pattern(pattern);
}

}

DaemonPowerState daemon_power_state_get() {
  std::lock_guard<std::mutex> lock(g_power_state_mutex);
  return read_power_state_locked();
}

void daemon_power_state_wait_change(unsigned int timeout_us) {
  intptr_t event_flag = -1;
  uint64_t pattern = 0;
  {
    std::lock_guard<std::mutex> lock(g_power_state_mutex);
    if (poll_event_flag_locked(&pattern)) {
      event_flag = g_state_event_flag;
      ++g_state_waiters;
    }
  }
  if (event_flag < 0) {
    usleep(timeout_us);
    return;
  }

  uint64_t result = 0;
  unsigned int remaining_us = timeout_us;
  (void)sceKernelWaitEventFlag(event_flag, ~pattern, kWaitModeOr, &result,
                               &remaining_us);

  std::lock_guard<std::mutex> lock(g_power_state_mutex);
  --g_state_waiters;
}

bool daemon_power_state_is_sleeping(DaemonPowerState state) {
  return state == DaemonPowerState::MainOnStandby ||
         state == DaemonPowerState::SuspendOnGoing;
}

bool daemon_power_state_is_sleeping() {
  return daemon_power_state_is_sleeping(daemon_power_state_get());
}
