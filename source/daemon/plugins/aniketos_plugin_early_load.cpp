/*
Copyright (C) 2026 ItsJokerZz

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
<http://www.gnu.org/licenses/>.
*/

#include "aniketos_backend/aniketos_plugin_early_load.hpp"

#include "aniketos_backend/aniketos_backend_compat.hpp"

#include "freebsd-helper.h"

#include <aniketos/proc_query.h>
#include <aniketos/pt.h>
#include <aniketos/ucred.h>
#include <ps5/kernel.h>

#include <cerrno>
#include <csignal>
#include <cstring>
#include <mutex>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/sysctl.h>
#include <sys/wait.h>
#include <unistd.h>

bool app_jailbreak_elevate_pid(pid_t pid);

namespace aniketos::daemon::backend {
namespace {

constexpr int64_t kEntryLookupTimeoutMs = 8000;
constexpr int64_t kEntryReachTimeoutMs = 15000;
constexpr int64_t kForcedStopTimeoutMs = 2000;
constexpr useconds_t kEntryLookupPollUs = 2000;
constexpr useconds_t kTraceStopPollUs = 1000;
constexpr int kResumeAttachAttempts = 10;
constexpr useconds_t kResumeAttachRetryUs = 100000;
constexpr uintptr_t kUserSpaceLimit = 0x800000000000ULL;
constexpr uintptr_t kDefaultMainModuleBase = 0x400000;
constexpr uint64_t kProcessBusyFlags = 0x4000000ULL | 0x2000ULL | 0x8000ULL;
constexpr int64_t kRapidRestartWindowMs = 5000;
constexpr int kRapidRestartLimit = 2;
constexpr int kZombieProcessState = 5;

struct ProcessSnapshot {
  std::string name;
  uint64_t flags = 0;
  int64_t start_sec = 0;
  int64_t start_usec = 0;
};

std::string errno_message(const char *context) {
  return std::string(context) + strerror(errno);
}

bool read_process_snapshot(pid_t pid, ProcessSnapshot &out) {
  alignas(kinfo_proc) uint8_t buffer[4096];
  size_t size = sizeof(buffer);
  int mib[4] = {CTL_KERN, KERN_PROC, KERN_PROC_PID, static_cast<int>(pid)};

  if (sysctl(mib, 4, buffer, &size, nullptr, 0) != 0 ||
      size < sizeof(kinfo_proc))
    return false;

  const auto *ki = reinterpret_cast<const kinfo_proc *>(buffer);
  if (ki->ki_pid != pid || ki->ki_stat == kZombieProcessState)
    return false;

  out.name.assign(ki->ki_comm, strnlen(ki->ki_comm, sizeof(ki->ki_comm)));
  out.flags = static_cast<uint64_t>(ki->ki_flag);
  out.start_sec = ki->ki_start.tv_sec;
  out.start_usec = ki->ki_start.tv_usec;
  return true;
}

unsigned remaining_ms(int64_t deadline) {
  const int64_t now = uptime_ms();
  return now >= deadline ? 0u : static_cast<unsigned>(deadline - now);
}

uintptr_t main_module_entry(pid_t pid) {
  const intptr_t entry = kernel_dynlib_entry_addr(pid, 0);
  if (entry <= 0)
    return 0;

  const intptr_t base = kernel_dynlib_mapbase_addr(pid, 0);
  const uintptr_t floor = base > 0 ? static_cast<uintptr_t>(base)
                                   : kDefaultMainModuleBase;
  uintptr_t address = static_cast<uintptr_t>(entry);
  if (address < floor)
    address += floor;
  return address < kUserSpaceLimit ? address : 0;
}

bool wait_for_main_entry(pid_t pid, uintptr_t &entry, std::string &error) {
  const int64_t deadline = uptime_ms() + kEntryLookupTimeoutMs;
  bool have_start_time = false;
  int64_t start_sec = 0;
  int64_t start_usec = 0;

  for (;;) {
    ProcessSnapshot process;
    if (read_process_snapshot(pid, process)) {
      if (!have_start_time) {
        start_sec = process.start_sec;
        start_usec = process.start_usec;
        have_start_time = true;
      } else if (start_sec != process.start_sec ||
                 start_usec != process.start_usec) {
        error = "target changed before its main module entry";
        return false;
      }

      if (process.name != "SceSysCore.elf" &&
          (process.flags & kProcessBusyFlags) == 0) {
        entry = main_module_entry(pid);
        if (entry)
          return true;
      }
    } else if (!aniketos_proc_is_alive(pid)) {
      error = "target ended before its main module entry";
      return false;
    }

    if (remaining_ms(deadline) == 0) {
      error = "no main module entry before timeout";
      return false;
    }

    usleep(kEntryLookupPollUs);
  }
}

int wait_for_stop(pid_t pid, unsigned timeout_ms, int &stop_signal) {
  const int64_t deadline = uptime_ms() + timeout_ms;

  for (;;) {
    int status = 0;
    const pid_t result = waitpid(pid, &status, WNOHANG);
    if (result == pid) {
      if (!WIFSTOPPED(status))
        return -1;
      stop_signal = WSTOPSIG(status);
      return 1;
    }
    if (result < 0 && errno != EINTR)
      return -1;
    if (remaining_ms(deadline) == 0)
      return 0;
    usleep(kTraceStopPollUs);
  }
}

class PtraceAuthGuard {
public:
  PtraceAuthGuard()
      : previous_auth_id_(set_ucred_to_ptrace()),
        active_(previous_auth_id_ != 0) {}
  ~PtraceAuthGuard() {
    if (active_)
      (void)set_proc_authid(getpid(), previous_auth_id_);
  }

  PtraceAuthGuard(const PtraceAuthGuard &) = delete;
  PtraceAuthGuard &operator=(const PtraceAuthGuard &) = delete;

  bool active() const { return active_; }

private:
  uintptr_t previous_auth_id_;
  bool active_;
};

struct RestartState {
  std::string title_id;
  int64_t plugin_stamp = 0;
  int64_t loaded_at_ms = 0;
  int rapid_restarts = 0;
  bool blocked = false;
};

std::mutex restart_mutex;
RestartState restart_state;

int64_t plugin_files_stamp(const std::vector<std::string> &paths) {
  int64_t stamp = 0;
  for (const std::string &path : paths) {
    struct stat info {};
    if (stat(path.c_str(), &info) == 0)
      stamp += static_cast<int64_t>(info.st_mtime) +
               static_cast<int64_t>(info.st_size);
  }
  return stamp;
}

}

EarlyEntryHold::~EarlyEntryHold() {
  std::string ignored;
  if (parked_)
    (void)resume(ignored);

  if (attached_) {
    PtraceAuthGuard auth;
    if (auth.active())
      restore_and_detach(true);
  }
}

bool EarlyEntryHold::write_bytes(const uint8_t *bytes, size_t length) {
  (void)kernel_mprotect(pid_, static_cast<intptr_t>(entry_), length,
                        PROT_READ | PROT_WRITE | PROT_EXEC);
  const bool written =
      pt_copyin(pid_, bytes, static_cast<intptr_t>(entry_), length) == 0;
  (void)kernel_mprotect(pid_, static_cast<intptr_t>(entry_), length,
                        protection_);
  return written;
}

void EarlyEntryHold::restore_and_detach(bool resume_target) {
  if (!attached_)
    return;

  if (armed_ && write_bytes(original_, sizeof(original_)))
    armed_ = false;

  if (pt_detach(pid_, 0) == 0)
    attached_ = false;

  if (resume_target)
    (void)kill(pid_, SIGCONT);
}

bool EarlyEntryHold::intercept(pid_t pid, std::string_view,
                                std::string &error) {
  if (pid <= 1) {
    error = "invalid target process";
    return false;
  }

  uintptr_t entry_address = 0;
  if (!wait_for_main_entry(pid, entry_address, error))
    return false;

  if (kernel_get_proc(pid) == 0 ||
      (kernel_get_ucred_uid(pid) != 0 && !app_jailbreak_elevate_pid(pid))) {
    error = "target process is unavailable or could not be elevated";
    return false;
  }

  pid_ = pid;
  entry_ = entry_address;

  PtraceAuthGuard auth;
  if (!auth.active()) {
    error = "cannot set the ptrace credentials";
    return false;
  }

  if (pt_attach(pid_) != 0) {
    error = errno_message("attach failed: ");
    return false;
  }

  attached_ = true;
  protection_ = kernel_get_vmem_protection(pid_, entry_, 1);
  if (protection_ < 0) {
    error = errno_message("could not read the entry protection: ");
    restore_and_detach(true);
    return false;
  }

  if (pt_copyout(pid_, static_cast<intptr_t>(entry_), original_,
                 sizeof(original_)) != 0) {
    error = errno_message("entry is not readable: ");
    restore_and_detach(true);
    return false;
  }

  armed_ = true;

  const uint8_t trap[sizeof(original_)] = {0xcc, original_[1]};
  uint8_t installed = 0;
  if (!write_bytes(trap, sizeof(trap)) ||
      pt_copyout(pid_, static_cast<intptr_t>(entry_), &installed, 1) != 0) {
    error = errno_message("could not place the entry stop: ");
    restore_and_detach(true);
    return false;
  }

  if (installed != 0xcc) {
    error = "entry stop did not install";
    restore_and_detach(true);
    return false;
  }

  const int64_t deadline = uptime_ms() + kEntryReachTimeoutMs;
  int resume_signal = SIGCONT;

  for (;;) {
    if (pt_continue(pid_, resume_signal) != 0) {
      error = errno_message("could not resume toward the entry: ");
      restore_and_detach(false);
      return false;
    }

    int stop_signal = 0;
    const int stop_result =
        wait_for_stop(pid_, remaining_ms(deadline), stop_signal);

    if (stop_result < 0) {
      attached_ = false;
      armed_ = false;
      error = "target ended before reaching its entry";
      return false;
    }

    if (stop_result == 0) {
      error = "target did not reach its entry before timeout";
      (void)kill(pid_, SIGSTOP);

      int ignored_signal = 0;
      const int forced_stop =
          wait_for_stop(pid_, kForcedStopTimeoutMs, ignored_signal);
      if (forced_stop < 0) {
        attached_ = false;
        armed_ = false;
      } else {
        restore_and_detach(true);
      }
      return false;
    }

    if (stop_signal == SIGTRAP) {
      struct reg regs {};
      if (pt_getregs(pid_, &regs) != 0) {
        error = errno_message("could not inspect the entry stop: ");
        restore_and_detach(false);
        return false;
      }

      if (static_cast<uintptr_t>(regs.r_rip) == entry_ + 1) {
        regs.r_rip = static_cast<decltype(regs.r_rip)>(entry_);
        if (pt_setregs(pid_, &regs) != 0 &&
            pt_setregs(pid_, &regs) != 0) {
          error = errno_message("could not step back onto the entry: ");
          restore_and_detach(false);
          return false;
        }
        break;
      }
    }

    resume_signal =
        (stop_signal == SIGTRAP || stop_signal == SIGSTOP) ? 0 : stop_signal;
  }

  const uint8_t spin[sizeof(original_)] = {0xeb, 0xfe};
  if (!write_bytes(spin, sizeof(spin))) {
    error = errno_message("could not park at the entry: ");
    restore_and_detach(false);
    return false;
  }

  if (pt_detach(pid_, 0) != 0) {
    error = errno_message("detach while parking failed: ");
    restore_and_detach(false);
    return false;
  }

  attached_ = false;
  parked_ = true;
  return true;
}

bool EarlyEntryHold::resume(std::string &error) {
  if (!parked_)
    return true;

  if (!aniketos_proc_is_alive(pid_)) {
    parked_ = false;
    error = "target ended while parked at its entry";
    return false;
  }

  PtraceAuthGuard auth;
  if (!auth.active()) {
    error = "cannot set the ptrace credentials to restore the entry";
    return false;
  }

  bool reattached = false;
  int attach_error = 0;
  for (int attempt = 0; attempt < kResumeAttachAttempts; ++attempt) {
    if (pt_attach(pid_) == 0) {
      reattached = true;
      break;
    }
    attach_error = errno;

    if (!aniketos_proc_is_alive(pid_)) {
      parked_ = false;
      error = "target ended while parked at its entry";
      return false;
    }

    if (attempt + 1 < kResumeAttachAttempts)
      usleep(kResumeAttachRetryUs);
  }

  if (!reattached) {
    errno = attach_error;
    error = errno_message("could not stop target to restore entry: ");
    return false;
  }

  attached_ = true;

  const bool restored = write_bytes(original_, sizeof(original_));
  if (restored)
    armed_ = false;

  const bool detached = pt_detach(pid_, 0) == 0;
  if (detached)
    attached_ = false;

  parked_ = !restored && detached;

  if (!restored) {
    error = "could not restore entry bytes";
    return false;
  }

  if (!detached) {
    error = "detach failed after restoring entry";
    return false;
  }

  return true;
}

bool restart_guard_allows(const std::string &title_id,
                          const std::vector<std::string> &paths) {
  std::lock_guard<std::mutex> lock(restart_mutex);
  RestartState &state = restart_state;
  const int64_t stamp = plugin_files_stamp(paths);
  const int64_t now = uptime_ms();

  if (state.title_id != title_id || state.plugin_stamp != stamp) {
    state = {};
    state.title_id = title_id;
    state.plugin_stamp = stamp;
  } else if (state.loaded_at_ms != 0 &&
             now - state.loaded_at_ms < kRapidRestartWindowMs) {
    ++state.rapid_restarts;
  } else {
    state.rapid_restarts = 0;
  }

  state.loaded_at_ms = 0;

  if (state.blocked)
    return false;

  if (state.rapid_restarts < kRapidRestartLimit)
    return true;

  state.blocked = true;
  notify("%s kept restarting with its plugins loaded at start-up; plugins "
         "are skipped for this game",
         title_id.c_str());
  return false;
}

void restart_guard_note_loaded(const std::string &title_id) {
  std::lock_guard<std::mutex> lock(restart_mutex);
  if (restart_state.title_id == title_id)
    restart_state.loaded_at_ms = uptime_ms();
}

}
