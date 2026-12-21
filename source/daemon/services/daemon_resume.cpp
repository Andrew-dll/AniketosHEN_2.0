/* Copyright (C) 2025 OnionHEN / LightningMods */

#include "daemon_ops.hpp"
#include "daemon_boot_guard.hpp"
#include "daemon_power_state.hpp"
#include "plugin_ipc_server.hpp"
#include "plugin_manager_runtime.hpp"
#include "sprx_plugin_manager_runtime.hpp"
#include <atomic>
#include <unistd.h>

namespace {

constexpr useconds_t kResumeSettleDelayUs = 1000 * 1000;
constexpr int kListenerReadyAttempts = 30;
constexpr useconds_t kListenerReadyPollIntervalUs = 100 * 1000;
constexpr unsigned int kPowerStatePollTimeoutUs = 1000 * 1000;

bool all_listeners_ready() {
  return control_tcp_is_listening() && crit_ipc_is_listening() &&
         aniketos::daemon::plugin_ipc::is_listening();
}

void restart_listeners() {
  restart_crit_ipc_server();
  control_tcp_restart();
  aniketos::daemon::plugin_ipc::restart();
}

void wait_for_listeners() {
  for (int attempt = 0; attempt < kListenerReadyAttempts; ++attempt) {
    if (all_listeners_ready())
      return;
    usleep(kListenerReadyPollIntervalUs);
  }
}

}

void *resume_recovery_thread(void *) noexcept {
  bool saw_sleeping_state = false;
  while (!g_stack_shutting_down.load(std::memory_order_acquire)) {
    const DaemonPowerState power_state = daemon_power_state_get();
    if (daemon_power_state_is_sleeping(power_state))
      saw_sleeping_state = true;
    boot_guard_note_power_state(power_state);
    if (saw_sleeping_state && power_state == DaemonPowerState::Working) {
      saw_sleeping_state = false;
      usleep(kResumeSettleDelayUs);
      restart_listeners();
      wait_for_listeners();
      if (aniketos::daemon::plugin_ipc::is_listening()) {
        aniketos::daemon::plugins::stop();
        aniketos::daemon::plugins::start();
        aniketos::daemon::sprx_plugins::reconcile();
      }
      toolbox_on_resume();
    }
    daemon_power_state_wait_change(kPowerStatePollTimeoutUs);
  }
  return nullptr;
}
