/* Copyright (C) 2025 OnionHEN / LightningMods */

#include "daemon_ops.hpp"
#include "daemon_power_state.hpp"
#include "globalconf.hpp"
#include "kbm_service.hpp"
#include "toolbox_injection.hpp"
#include <aniketos/inject_stage.h>
#include <aniketos/platform.h>
#include <aniketos/proc_query.h>
#include <aniketos/ready.h>
#include <aniketos/settings.hpp>
#include <ps5/kernel.h>

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <mutex>
#include <pthread.h>
#include <unistd.h>

extern "C" {
bool Inject_Toolbox(int pid, uint8_t *elf, aniketos_inject_stage *stage_out);
extern uint8_t shellui_elf_start[];
int sceSystemServiceGetAppIdOfRunningBigApp(void);
}

namespace {

aniketos::ToolboxInject g_toolbox_injector;
std::atomic<pid_t> g_last_shellui_pid{0};
std::atomic<uint32_t> g_rest_gen{0};

struct RestInjectJob {
  pid_t exec_pid;
  pid_t previous_pid;
  uint32_t generation;
};

pid_t toolbox_live_pid() {
  return static_cast<pid_t>(get_shellui_pid());
}

bool toolbox_already_ready(pid_t pid) {
  return pid > 0 && g_toolbox_injector.is_ready_for(pid);
}

void toolbox_remember_pid(pid_t pid) {
  if (pid > 1)
    g_last_shellui_pid.store(pid, std::memory_order_release);
}

constexpr const char *kShellUiReadySprx[] = {
    "libSceNpTrophy.sprx",
    "libSceNpTrophy2.sprx",
};
constexpr useconds_t kSprxPollUs = 20 * 1000;
constexpr int kSprxPollMax = 300;
constexpr int kRestRetryMax = 4;
constexpr useconds_t kRestRetryDelayUs[] = {
    500 * 1000,
    1000 * 1000,
    2000 * 1000,
};
constexpr int kTargetResolveMax = 30;
constexpr useconds_t kTargetResolveDelayUs = 1000 * 1000;
constexpr int kKstuffReadyTimeoutMs = 5000;
constexpr int kKstuffReadyPollMs = 10;
constexpr int kInjectAttempts = 3;
constexpr int kInjectRetryDelaySeconds = 2;
constexpr int kInjectReadyTimeoutMs = 45 * 1000;
constexpr int kInjectReadyPollMs = 10;

bool toolbox_sprx_loaded(pid_t pid, const char *sprx_name) {
  uint32_t handle = static_cast<uint32_t>(-1);
  return kernel_dynlib_handle(pid, sprx_name, &handle) == 0 &&
         handle != static_cast<uint32_t>(-1);
}

bool toolbox_wait_one_sprx(pid_t pid, uint32_t generation,
                           const char *sprx_name) {
  for (int poll = 0; poll < kSprxPollMax; ++poll) {
    if (g_rest_gen.load(std::memory_order_acquire) != generation)
      return false;
    if (!isProcessAlive(pid))
      return false;
    if (toolbox_sprx_loaded(pid, sprx_name))
      return true;
    if (poll + 1 < kSprxPollMax)
      usleep(kSprxPollUs);
  }
  return false;
}

bool toolbox_wait_shellui_sprx(pid_t pid, uint32_t generation) {
  for (const char *sprx_name : kShellUiReadySprx) {
    if (!toolbox_wait_one_sprx(pid, generation, sprx_name))
      return false;
  }
  return true;
}

bool toolbox_wait_resume_delay(pid_t pid, uint32_t generation) {
  uint64_t delay = g_settings.snapshot().rest_mode_delay_seconds;
  if (delay > static_cast<uint64_t>(aniketos::kRestModeDelayMaxSeconds))
    delay = aniketos::kRestModeDelayMaxSeconds;
  if (delay == 0)
    return true;

  for (uint64_t elapsed = 0; elapsed < delay; ++elapsed) {
    if (g_rest_gen.load(std::memory_order_acquire) != generation)
      return false;
    if (!isProcessAlive(pid))
      return false;
    sleep(1);
  }
  return g_rest_gen.load(std::memory_order_acquire) == generation &&
         isProcessAlive(pid);
}

#include "toolbox_wait_started.inc"

void toolbox_wait_kstuff() {
  (void)aniketos_ready_wait(ANIKETOS_READY_KSTUFF, kKstuffReadyTimeoutMs,
                            kKstuffReadyPollMs);
}

bool big_app_running() {
  return sceSystemServiceGetAppIdOfRunningBigApp() >= 0;
}

bool toolbox_wait_no_big_app(pid_t shellui_pid) {
  if (!big_app_running())
    return true;
  static std::atomic<int> waiting{0};
  if (waiting.fetch_add(1, std::memory_order_acq_rel) == 0)
    aniketos_notify(true, "notify.toolbox.waiting_for_app");
  bool alive = true;
  while (alive && big_app_running()) {
    alive = shellui_pid <= 1 || isProcessAlive(shellui_pid);
    if (alive)
      sleep(2);
  }
  waiting.fetch_sub(1, std::memory_order_acq_rel);
  return alive;
}

void toolbox_notify_outcome(const aniketos::ToolboxInjectionOutcome &outcome) {
  switch (outcome.result) {
  case aniketos::ToolboxInjectionResult::AlreadyReady:
  case aniketos::ToolboxInjectionResult::Injected:
    break;
  case aniketos::ToolboxInjectionResult::TargetNotFound:
    aniketos_notify(true, "notify.toolbox.no_shellui_pid");
    break;
  case aniketos::ToolboxInjectionResult::InjectFailed:
    aniketos_notify(true, "notify.toolbox.inject_failed");
    break;
  case aniketos::ToolboxInjectionResult::ReadyTimeout:
    aniketos_notify(true, "notify.toolbox.load_timeout");
    break;
  case aniketos::ToolboxInjectionResult::TargetChanged:
    aniketos_notify(true, "notify.toolbox.shellui_restarted");
    break;
  }
}

bool toolbox_inject_immediate(pid_t expected_pid = 0) {
  const pid_t observed_pid =
      expected_pid > 1 ? expected_pid : toolbox_live_pid();
  if (toolbox_already_ready(observed_pid)) {
    toolbox_remember_pid(observed_pid);
    toolbox_notify_outcome({aniketos::ToolboxInjectionResult::AlreadyReady,
                            observed_pid});
    return true;
  }

  if (!toolbox_wait_no_big_app(observed_pid))
    return false;
  toolbox_wait_kstuff();

  const aniketos::ToolboxInjectionOutcome outcome = g_toolbox_injector.inject(
      []() -> pid_t { return toolbox_live_pid(); },
      [](pid_t pid) -> bool {
        toolbox_wait_started(pid);
        for (int attempt = 1; attempt <= kInjectAttempts; ++attempt) {
          aniketos_inject_stage stage = ANIKETOS_INJECT_ATTACH;
          bool injected = false;
          {
            std::lock_guard<std::mutex> lock(aniketos::daemon::inject_mutex());
            injected = Inject_Toolbox(static_cast<int>(pid), shellui_elf_start,
                                      &stage);
          }
          if (injected)
            return true;
          if (!aniketos_inject_failure_retryable(stage))
            return aniketos_ready_matches_pid(
                       ANIKETOS_READY_TOOLBOX_LOADING, pid) ||
                   g_toolbox_injector.is_ready_for(pid);
          if (attempt == kInjectAttempts || !isProcessAlive(pid))
            return false;
          sleep(kInjectRetryDelaySeconds);
        }
        return false;
      },
      kInjectReadyTimeoutMs, kInjectReadyPollMs, expected_pid);

  if (outcome.result != aniketos::ToolboxInjectionResult::TargetChanged)
    toolbox_remember_pid(outcome.pid);
  toolbox_notify_outcome(outcome);
  return outcome.ready();
}

bool toolbox_inject_rest(pid_t exec_pid, pid_t previous_pid,
                         uint32_t generation, bool apply_user_delay,
                         bool &replacement_announced) {
  const bool replacement = previous_pid > 1 && previous_pid != exec_pid;
  if (!toolbox_wait_shellui_sprx(exec_pid, generation))
    return false;
  if (apply_user_delay && !toolbox_wait_resume_delay(exec_pid, generation))
    return false;
  if (g_rest_gen.load(std::memory_order_acquire) != generation)
    return false;
  if (replacement && !replacement_announced) {
    aniketos_notify(true, "notify.rest.reactivating");
    replacement_announced = true;
  }
  return toolbox_inject_immediate(exec_pid);
}

void *toolbox_rest_worker(void *arg) {
  auto *job_ptr = static_cast<RestInjectJob *>(arg);
  const RestInjectJob job = *job_ptr;
  delete job_ptr;
  bool replacement_announced = false;
  for (int attempt = 0; attempt < kRestRetryMax; ++attempt) {
    if (g_rest_gen.load(std::memory_order_acquire) != job.generation)
      break;
    pid_t target = job.exec_pid;
    if (target <= 1) {
      for (int resolve_attempt = 0;
           resolve_attempt < kTargetResolveMax && target <= 1;
           ++resolve_attempt) {
        target = toolbox_live_pid();
        if (target <= 1 && resolve_attempt + 1 < kTargetResolveMax)
          usleep(kTargetResolveDelayUs);
      }
    }
    if (target > 1 &&
        toolbox_inject_rest(target, job.previous_pid, job.generation,
                            attempt == 0, replacement_announced))
      return nullptr;
    if (attempt + 1 < kRestRetryMax)
      usleep(kRestRetryDelayUs[attempt]);
  }
  return nullptr;
}

void start_rest_inject(pid_t exec_pid) {
  if (exec_pid > 1 && daemon_power_state_is_sleeping()) {
    toolbox_remember_pid(exec_pid);
    return;
  }
  const pid_t previous_pid =
      exec_pid > 1
          ? g_last_shellui_pid.exchange(exec_pid, std::memory_order_acq_rel)
          : g_last_shellui_pid.load(std::memory_order_acquire);
  const uint32_t generation =
      g_rest_gen.fetch_add(1, std::memory_order_acq_rel) + 1;
  auto *job = new RestInjectJob{exec_pid, previous_pid, generation};
  pthread_t thread{};
  if (pthread_create(&thread, nullptr, toolbox_rest_worker, job) != 0) {
    delete job;
    bool replacement_announced = false;
    (void)toolbox_inject_rest(exec_pid, previous_pid, generation, true,
                              replacement_announced);
    return;
  }
  pthread_detach(thread);
}

}

void toolbox_on_new_shellui(pid_t pid) {
  aniketos_ready_clear(ANIKETOS_READY_TOOLBOX);
  aniketos_ready_clear(ANIKETOS_READY_TOOLBOX_LOADING);
  char claim[64];
  snprintf(claim, sizeof(claim), ANIKETOS_READY_TOOLBOX_CLAIM_FMT,
           static_cast<int>(pid));
  aniketos_ready_clear(claim);
  if (daemon_power_state_is_sleeping()) {
    toolbox_remember_pid(pid);
    return;
  }
  start_rest_inject(pid);
}

void toolbox_on_resume() {
  if (daemon_power_state_is_sleeping())
    return;
  const pid_t pid = toolbox_live_pid();
  if (pid <= 1) {
    start_rest_inject(0);
    return;
  }
  if (toolbox_already_ready(pid)) {
    toolbox_remember_pid(pid);
    return;
  }
  start_rest_inject(pid);
}

bool cmd_enable_toolbox() {
  return toolbox_inject_immediate();
}
