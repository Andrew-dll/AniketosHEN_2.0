/* Copyright (C) 2025 OnionHEN / LightningMods */

#pragma once

#include <mutex>
#include <sys/types.h>

#include <aniketos/ready.h>

namespace aniketos {

enum class ToolboxInjectionResult {
  AlreadyReady,
  Injected,
  TargetNotFound,
  InjectFailed,
  ReadyTimeout,
  TargetChanged,
};

struct ToolboxInjectionOutcome {
  ToolboxInjectionResult result;
  pid_t pid;

  bool ready() const noexcept {
    return result == ToolboxInjectionResult::AlreadyReady ||
           result == ToolboxInjectionResult::Injected;
  }
};

class ToolboxInject final {
public:
  bool is_ready_for(pid_t pid) const noexcept {
    return aniketos_ready_matches_pid(ANIKETOS_READY_TOOLBOX, pid);
  }

  template <typename ResolvePid, typename InjectFn>
  ToolboxInjectionOutcome inject(ResolvePid resolve_pid, InjectFn inject_fn,
                                 int timeout_ms, int poll_ms,
                                 pid_t expected_pid = 0) {
    std::lock_guard<std::mutex> lock(mutex_);

    const pid_t resolved_before = resolve_pid();
    if (expected_pid > 1 && resolved_before > 1 &&
        resolved_before != expected_pid) {
      return {ToolboxInjectionResult::TargetChanged, expected_pid};
    }
    const pid_t pid = expected_pid > 1 ? expected_pid : resolved_before;
    if (pid <= 0) {
      return {ToolboxInjectionResult::TargetNotFound, pid};
    }
    if (is_ready_for(pid)) {
      return {ToolboxInjectionResult::AlreadyReady, pid};
    }
    if (aniketos_ready_matches_pid(ANIKETOS_READY_TOOLBOX_LOADING, pid)) {
      if (!aniketos_ready_wait_pid(ANIKETOS_READY_TOOLBOX, pid, timeout_ms,
                                   poll_ms)) {
        return {ToolboxInjectionResult::ReadyTimeout, pid};
      }
      return {ToolboxInjectionResult::Injected, pid};
    }

    aniketos_ready_clear(ANIKETOS_READY_TOOLBOX);
    aniketos_ready_clear(ANIKETOS_READY_TOOLBOX_LOADING);
    if (!inject_fn(pid)) {
      aniketos_ready_clear(ANIKETOS_READY_TOOLBOX);
      return {ToolboxInjectionResult::InjectFailed, pid};
    }
    if (!aniketos_ready_wait_pid(ANIKETOS_READY_TOOLBOX, pid, timeout_ms,
                                 poll_ms)) {
      aniketos_ready_clear(ANIKETOS_READY_TOOLBOX);
      return {ToolboxInjectionResult::ReadyTimeout, pid};
    }

    const pid_t resolved_after = resolve_pid();
    if (resolved_after > 1 && resolved_after != pid) {
      aniketos_ready_clear(ANIKETOS_READY_TOOLBOX);
      return {ToolboxInjectionResult::TargetChanged, pid};
    }
    return {ToolboxInjectionResult::Injected, pid};
  }

private:
  std::mutex mutex_;
};

}
