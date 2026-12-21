/* Copyright (C) 2026 OnionHEN / LightningMods */

#include <aniketos/proc_query.h>
#include <aniketos/pt.h>
#include <aniketos/sprx_loader.hpp>
#include <aniketos/ucred.h>

#include <ps5/kernel.h>
#include <ps5/mdbg.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <string>
#include <sys/mman.h>
#include <unistd.h>

namespace aniketos::sprx {
namespace {

constexpr char kLoadStartModuleNid[] = "wzvqT4UqKX8";
constexpr char kPthreadCreateNid[] = "OxhIB8LB-PQ";
constexpr char kDlsymNid[] = "LwG8g3niqwA";
constexpr size_t kPageSize = 0x1000;
constexpr size_t kContextOffsetPath = 0x100;
constexpr size_t kContextOffsetPluginLoad = 0x80;
constexpr size_t kContextOffsetPluginUnload = 0xC0;
constexpr int64_t kPendingResult = INT64_MIN;

constexpr std::array<uint8_t, 129> kLoadThreadStub = {
    0x55,
    0x48, 0x89, 0xE5,
    0x53,
    0x48, 0x83, 0xE4, 0xF0,
    0x48, 0x83, 0xEC, 0x10,
    0x48, 0x89, 0xFB,
    0x48, 0x8B, 0x7B, 0x08,
    0x31, 0xF6,
    0x31, 0xD2,
    0x31, 0xC9,
    0x45, 0x31, 0xC0,
    0x45, 0x31, 0xC9,
    0xFF, 0x13,
    0x48, 0x63, 0xC0,
    0x48, 0x89, 0x04, 0x24,
    0x85, 0xC0,
    0x78, 0x43,
    0x48, 0x83, 0x7B, 0x18, 0x00,
    0x74, 0x3C,
    0x89, 0xC7,
    0x48, 0x8B, 0x73, 0x20,
    0x48, 0x8D, 0x53, 0x38,
    0xFF, 0x53, 0x18,
    0x85, 0xC0,
    0x75, 0x2B,
    0x31, 0xFF,
    0x31, 0xF6,
    0xFF, 0x53, 0x38,
    0x48, 0x63, 0xC0,
    0x48, 0x89, 0x43, 0x30,
    0x85, 0xC0,
    0x74, 0x19,
    0x8B, 0x3C, 0x24,
    0x48, 0x8B, 0x73, 0x28,
    0x48, 0x8D, 0x53, 0x38,
    0xFF, 0x53, 0x18,
    0x85, 0xC0,
    0x75, 0x07,
    0x31, 0xFF,
    0x31, 0xF6,
    0xFF, 0x53, 0x38,
    0x48, 0x8B, 0x04, 0x24,
    0x48, 0x89, 0x43, 0x10,
    0x48, 0x8B, 0x5D, 0xF8,
    0x48, 0x89, 0xEC,
    0x5D,
    0xC3
};

struct RemoteContext {
  uint64_t load_start_module;
  uint64_t path;
  int64_t result;
  uint64_t dlsym;
  uint64_t plugin_load_name;
  uint64_t plugin_unload_name;
  int64_t plugin_result;
  uint64_t symbol;
};

static_assert(sizeof(RemoteContext) == 64,
              "unexpected remote context size");
static_assert(sizeof(RemoteContext) <= kContextOffsetPluginLoad,
              "context overlaps the symbol names");

class ScopedPtrace {
public:
  explicit ScopedPtrace(pid_t pid) noexcept : pid_(pid) {
    previous_authid_ = set_ucred_to_ptrace();
    if (previous_authid_ != 0 && pt_attach(pid_) == 0)
      attached_ = true;
  }

  ScopedPtrace(const ScopedPtrace &) = delete;
  ScopedPtrace &operator=(const ScopedPtrace &) = delete;

  ~ScopedPtrace() noexcept {
    detach();
    if (previous_authid_ != 0)
      (void)set_proc_authid(getpid(), previous_authid_);
  }

  bool ready() const noexcept { return attached_; }

  bool attach() noexcept {
    if (attached_)
      return true;
    if (pt_attach(pid_) != 0)
      return false;
    attached_ = true;
    return true;
  }

  bool detach() noexcept {
    if (!attached_)
      return true;
    if (pt_detach(pid_, 0) != 0)
      return false;
    attached_ = false;
    return true;
  }

private:
  pid_t pid_;
  uintptr_t previous_authid_ = 0;
  bool attached_ = false;
};

LoadResult result_with(LoadStatus status, pid_t pid) noexcept {
  LoadResult result;
  result.status = status;
  result.pid = pid;
  result.underlying_status = status;
  return result;
}

}

bool PtraceSprxRuntime::find_loaded(pid_t pid, std::string_view module_name,
                                    ModuleInfo *out) const noexcept {
  if (pid <= 1 || module_name.empty() || !out)
    return false;
  const std::string name(module_name.data(), module_name.size());
  uint32_t handle = 0;
  if (kernel_dynlib_handle(pid, name.c_str(), &handle) != 0 || handle == 0)
    return false;
  out->handle = handle;
  return true;
}

LoadResult PtraceSprxRuntime::load(pid_t pid, std::string_view path,
                                   std::string_view module_name,
                                   const LoadOptions &options) noexcept {
  static std::mutex mutex;
  std::lock_guard<std::mutex> lock(mutex);

  if (pid <= 1 || path.empty() || module_name.empty())
    return result_with(LoadStatus::InvalidArgument, pid);
  if (options.timeout_ms == 0 || options.poll_ms == 0 ||
      options.poll_ms > options.timeout_ms)
    return result_with(LoadStatus::InvalidArgument, pid);
  if (!aniketos_proc_is_alive(pid))
    return result_with(LoadStatus::TargetNotFound, pid);

  ScopedPtrace session(pid);
  if (!session.ready())
    return result_with(LoadStatus::AttachFailed, pid);

  const intptr_t load_fn = pt_resolve(pid, kLoadStartModuleNid);
  const intptr_t pthread_create_fn = pt_resolve(pid, kPthreadCreateNid);
  const intptr_t dlsym_fn =
      options.call_plugin_load ? pt_resolve(pid, kDlsymNid) : 0;
  if (load_fn == 0 || pthread_create_fn == 0)
    return result_with(LoadStatus::ResolveFailed, pid);

  const intptr_t context_page = pt_mmap(
      pid, 0, kPageSize, PROT_READ | PROT_WRITE,
      MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
  const intptr_t code_page = pt_mmap(
      pid, 0, kPageSize, PROT_READ | PROT_WRITE,
      MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
  const intptr_t thread_page = pt_mmap(
      pid, 0, kPageSize, PROT_READ | PROT_WRITE,
      MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
  if (context_page <= 0 || code_page <= 0 || thread_page <= 0) {
    bool cleanup_ok = true;
    if (context_page > 0)
      cleanup_ok = pt_munmap(pid, context_page, kPageSize) == 0 && cleanup_ok;
    if (code_page > 0)
      cleanup_ok = pt_munmap(pid, code_page, kPageSize) == 0 && cleanup_ok;
    if (thread_page > 0)
      cleanup_ok = pt_munmap(pid, thread_page, kPageSize) == 0 && cleanup_ok;
    LoadResult result = result_with(LoadStatus::AllocationFailed, pid);
    result.cleanup_ok = cleanup_ok;
    return result;
  }

  const auto cleanup_all = [&]() noexcept {
    bool ok = true;
    ok = pt_munmap(pid, context_page, kPageSize) == 0 && ok;
    ok = pt_munmap(pid, code_page, kPageSize) == 0 && ok;
    ok = pt_munmap(pid, thread_page, kPageSize) == 0 && ok;
    return ok;
  };

  const auto cleanup_after_load = [&]() noexcept {
    bool ok = true;
    ok = pt_munmap(pid, context_page, kPageSize) == 0 && ok;
    ok = pt_munmap(pid, thread_page, kPageSize) == 0 && ok;
    return ok;
  };

  const auto fail_with_cleanup = [&](LoadStatus status) noexcept {
    LoadResult result = result_with(status, pid);
    result.cleanup_ok = cleanup_all();
    return result;
  };

  RemoteContext context{};
  context.load_start_module = static_cast<uint64_t>(load_fn);
  context.path = static_cast<uint64_t>(context_page + kContextOffsetPath);
  context.result = kPendingResult;
  context.dlsym = static_cast<uint64_t>(dlsym_fn);
  context.plugin_load_name =
      static_cast<uint64_t>(context_page + kContextOffsetPluginLoad);
  context.plugin_unload_name =
      static_cast<uint64_t>(context_page + kContextOffsetPluginUnload);
  context.plugin_result = kPendingResult;
  static constexpr char kPluginLoad[] = "plugin_load";
  static constexpr char kPluginUnload[] = "plugin_unload";
  const std::string path_copy(path.data(), path.size());
  if (path_copy.size() + 1 > kPageSize - kContextOffsetPath ||
      pt_copyin(pid, &context, context_page, sizeof(context)) != 0 ||
      pt_copyin(pid, kPluginLoad, context.plugin_load_name,
                sizeof(kPluginLoad)) != 0 ||
      pt_copyin(pid, kPluginUnload, context.plugin_unload_name,
                sizeof(kPluginUnload)) != 0 ||
      pt_copyin(pid, path_copy.c_str(), context.path,
                path_copy.size() + 1) != 0 ||
      pt_copyin(pid, kLoadThreadStub.data(), code_page,
                kLoadThreadStub.size()) != 0)
    return fail_with_cleanup(LoadStatus::WriteFailed);

  if (pt_mprotect(pid, code_page, kPageSize, PROT_READ | PROT_EXEC) != 0)
    return fail_with_cleanup(LoadStatus::ProtectFailed);

  const long thread_rc = pt_call(
      pid, pthread_create_fn, static_cast<uint64_t>(thread_page),
      uint64_t{0}, static_cast<uint64_t>(code_page),
      static_cast<uint64_t>(context_page), uint64_t{0}, uint64_t{0});
  if (thread_rc != 0) {
    LoadResult result = result_with(LoadStatus::ThreadCreateFailed, pid);
    result.remote_result = thread_rc;
    result.cleanup_ok = cleanup_all();
    return result;
  }
  if (!session.detach()) {
    LoadResult result = result_with(LoadStatus::AttachFailed, pid);
    result.cleanup_ok = false;
    return result;
  }

  const auto deadline = std::chrono::steady_clock::now() +
                        std::chrono::milliseconds(options.timeout_ms);
  ModuleInfo info;
  bool loaded = false;
  int64_t published = kPendingResult;
  while (std::chrono::steady_clock::now() < deadline) {
    if (!aniketos_proc_is_alive(pid))
      break;

    int64_t result_value = kPendingResult;
    const bool result_ready =
        mdbg_copyout(pid, context_page + offsetof(RemoteContext, result),
                     &result_value, sizeof(result_value)) == 0 &&
        result_value != kPendingResult;
    if (result_ready) {
      published = result_value;
      if (published < 0) {
        loaded = false;
        break;
      }
    }

    if (find_loaded(pid, module_name, &info)) {
      loaded = true;
      if (result_ready)
        break;
    }

    const uint64_t poll_us =
        std::min<uint64_t>(static_cast<uint64_t>(options.poll_ms) * 1000ULL,
                           5000000ULL);
    usleep(static_cast<useconds_t>(poll_us));
  }

  LoadStatus status = LoadStatus::Loaded;
  if (!loaded) {
    if (!aniketos_proc_is_alive(pid))
      status = LoadStatus::TargetExited;
    else if (published != kPendingResult && published < 0)
      status = LoadStatus::RemoteError;
    else
      status = LoadStatus::Timeout;
  }
  LoadResult result = result_with(status, pid);
  if (published != kPendingResult)
    result.remote_result = published;
  if (loaded)
    result.module_handle = info.handle;

  if (session.attach()) {
    RemoteContext finished{};
    const bool read_ok =
        pt_copyout(pid, context_page, &finished, sizeof(finished)) == 0;
    if (read_ok && finished.result != kPendingResult)
      result.remote_result = finished.result;
    if (read_ok && finished.plugin_result != kPendingResult) {
      result.plugin_load_called = true;
      result.plugin_load_result = static_cast<int32_t>(finished.plugin_result);
    }
    if (read_ok && finished.result != kPendingResult)
      result.cleanup_ok = cleanup_after_load();
    else
      result.cleanup_ok = false;
    if (!session.detach())
      result.cleanup_ok = false;
  } else {
    result.cleanup_ok = false;
  }

  return result;
}

}
