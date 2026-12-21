#include "daemon_boot_guard.hpp"

#include <aniketos/boot_safety.h>
#include <aniketos/ready.h>

#include <atomic>
#include <mutex>
#include <pthread.h>
#include <unistd.h>

namespace {
constexpr unsigned kBootstrapDoneWaitSeconds = 30 * 60;

bool g_power_was_working = false;
std::atomic<bool> g_start_ended{false};
std::mutex g_boot_state_mutex;

void sleep_seconds(unsigned seconds) {
  while (seconds > 0)
    seconds = sleep(seconds);
}

bool start_ended() {
  return g_start_ended.load(std::memory_order_acquire);
}

void *mark_running_thread(void *) {
  unsigned waited = 0;
  for (; waited < kBootstrapDoneWaitSeconds &&
         !aniketos_ready_is_set(ANIKETOS_FLAG_BOOTSTRAP_DONE) &&
         !start_ended();
       ++waited) {
    sleep_seconds(1);
  }
  if (waited == kBootstrapDoneWaitSeconds || start_ended())
    return nullptr;
  for (unsigned left = ANIKETOS_BOOT_RUNNING_AFTER_SECONDS; left > 0;) {
    left = sleep(left);
    if (start_ended())
      return nullptr;
  }
  std::lock_guard<std::mutex> lock(g_boot_state_mutex);
  if (start_ended())
    return nullptr;
  (void)aniketos_boot_guard_mark_running(ANIKETOS_BOOT_STATE_PATH);
  return nullptr;
}
}

void boot_guard_mark_running_later() {
  pthread_t thread{};
  if (pthread_create(&thread, nullptr, mark_running_thread, nullptr) == 0)
    pthread_detach(thread);
}

void boot_guard_note_power_state(DaemonPowerState state) {
  if (state == DaemonPowerState::Working) {
    g_power_was_working = true;
    return;
  }
  if (!g_power_was_working)
    return;
  g_power_was_working = false;
  std::lock_guard<std::mutex> lock(g_boot_state_mutex);
  g_start_ended.store(true, std::memory_order_release);
  (void)aniketos_boot_guard_mark_ended(ANIKETOS_BOOT_STATE_PATH);
}
