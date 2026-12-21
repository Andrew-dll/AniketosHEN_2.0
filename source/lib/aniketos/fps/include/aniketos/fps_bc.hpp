/* Copyright (C) 2026 OnionHEN / LightningMods */
#pragma once

#include <cstdint>
#include <sys/types.h>

namespace aniketos {
namespace fps {

enum class BcHookStatus : uint8_t {
  NotAttempted,
  Ok,
  ProcessGone,
  HijackFailed,
  GnmDriverNotFound,
  SymbolNotFound,
  DisasmFailed,
  AllocFailed,
  MprotectFailed,
  WriteFailed,
  ReadFailed,
};

const char *bc_hook_status_name(BcHookStatus status);

class BcGnmHook {
public:
  BcGnmHook() = default;
  ~BcGnmHook();
  BcGnmHook(const BcGnmHook &) = delete;
  BcGnmHook &operator=(const BcGnmHook &) = delete;

  BcHookStatus install(pid_t pid);
  void reset();

  bool installed() const { return installed_; }
  bool sample(uint64_t *count, BcHookStatus *status = nullptr);

  pid_t pid() const { return pid_; }
  uint64_t target_addr() const { return target_va_; }
  uint64_t counter_addr() const { return counter_va_; }
  uint32_t hook_len() const { return hook_len_; }

private:
  struct Impl;

  Impl *impl_ = nullptr;
  pid_t pid_ = -1;
  uint64_t target_va_ = 0;
  uint64_t counter_va_ = 0;
  uint32_t hook_len_ = 0;
  bool installed_ = false;
};

}
}
