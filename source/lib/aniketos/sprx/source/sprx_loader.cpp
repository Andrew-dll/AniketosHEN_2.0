/* Copyright (C) 2026 OnionHEN / LightningMods */

#include <aniketos/sprx_loader.hpp>

#include <algorithm>
#include <cctype>
#include <climits>
#include <cstdlib>
#include <mutex>
#include <sys/stat.h>
#include <unistd.h>

namespace aniketos::sprx {
namespace {

constexpr uint32_t kMaxLoadAttempts = 10;
constexpr uint64_t kMaxRetryDelayUs = 5000000;
constexpr size_t kMaxModuleNameLength = 255;

bool has_parent_component(std::string_view path) noexcept {
  size_t start = 0;
  while (start < path.size()) {
    const size_t slash = path.find('/', start);
    const size_t end = slash == std::string_view::npos ? path.size() : slash;
    if (path.substr(start, end - start) == "..")
      return true;
    start = slash == std::string_view::npos ? path.size() : slash + 1;
  }
  return false;
}

bool ends_with_ci(std::string_view value, std::string_view suffix) noexcept {
  if (suffix.size() > value.size())
    return false;
  const size_t offset = value.size() - suffix.size();
  for (size_t i = 0; i < suffix.size(); ++i) {
    const auto a = static_cast<unsigned char>(value[offset + i]);
    const auto b = static_cast<unsigned char>(suffix[i]);
    if (std::tolower(a) != std::tolower(b))
      return false;
  }
  return true;
}

bool valid_title_id(std::string_view title_id) noexcept {
  if (title_id.size() < 4 || title_id.size() > 16)
    return false;
  for (const unsigned char c : title_id) {
    if (!std::isalnum(c) && c != '-' && c != '_')
      return false;
  }
  return true;
}

bool canonicalize_file(std::string_view path, std::string *out) {
  if (!out || path.empty() || path.size() >= PATH_MAX)
    return false;
  const std::string input(path);
  char resolved[PATH_MAX] = {};
  if (!realpath(input.c_str(), resolved))
    return false;
  struct stat st {};
  if (stat(resolved, &st) != 0 || !S_ISREG(st.st_mode))
    return false;
  *out = resolved;
  return true;
}

bool is_retryable(LoadStatus status) noexcept {
  switch (status) {
  case LoadStatus::TargetNotFound:
  case LoadStatus::AttachFailed:
  case LoadStatus::ResolveFailed:
  case LoadStatus::AllocationFailed:
  case LoadStatus::ProtectFailed:
  case LoadStatus::ThreadCreateFailed:
  case LoadStatus::Timeout:
  case LoadStatus::TargetExited:
  case LoadStatus::RemoteError:
    return true;
  default:
    return false;
  }
}

std::string_view basename_of(std::string_view path) noexcept {
  const size_t slash = path.find_last_of('/');
  return slash == std::string_view::npos ? path : path.substr(slash + 1);
}

LoadResult failure(LoadStatus status, pid_t pid) noexcept {
  LoadResult result;
  result.status = status;
  result.pid = pid;
  result.underlying_status = status;
  return result;
}

}

const char *load_status_name(LoadStatus status) noexcept {
  switch (status) {
  case LoadStatus::Loaded: return "loaded";
  case LoadStatus::AlreadyLoaded: return "already-loaded";
  case LoadStatus::InvalidArgument: return "invalid-argument";
  case LoadStatus::InvalidPath: return "invalid-path";
  case LoadStatus::CanonicalizeFailed: return "canonicalize-failed";
  case LoadStatus::PolicyDenied: return "policy-denied";
  case LoadStatus::AccessPrepareFailed: return "access-prepare-failed";
  case LoadStatus::AccessRestoreFailed: return "access-restore-failed";
  case LoadStatus::TargetNotFound: return "target-not-found";
  case LoadStatus::AttachFailed: return "attach-failed";
  case LoadStatus::ResolveFailed: return "resolve-failed";
  case LoadStatus::AllocationFailed: return "allocation-failed";
  case LoadStatus::WriteFailed: return "write-failed";
  case LoadStatus::ProtectFailed: return "protect-failed";
  case LoadStatus::ThreadCreateFailed: return "thread-create-failed";
  case LoadStatus::Timeout: return "timeout";
  case LoadStatus::TargetExited: return "target-exited";
  case LoadStatus::RetryExhausted: return "retry-exhausted";
  case LoadStatus::CleanupFailed: return "cleanup-failed";
  case LoadStatus::RemoteError: return "remote-error";
  }
  return "unknown";
}

SprxLoader::SprxLoader(IRemoteSprxRuntime &runtime,
                       ITargetAccessPolicy &access_policy,
                       const TitleIdAllowlist &allowlist) noexcept
    : runtime_(runtime), access_policy_(access_policy), allowlist_(allowlist) {}

bool TitleIdAllowlist::add_exact(std::string_view title_id) {
  if (!valid_title_id(title_id))
    return false;
  exact_.emplace_back(title_id);
  return true;
}

bool TitleIdAllowlist::add_prefix(std::string_view prefix) {
  if (!valid_title_id(prefix))
    return false;
  prefixes_.emplace_back(prefix);
  return true;
}

bool TitleIdAllowlist::allows(std::string_view title_id) const noexcept {
  if (!valid_title_id(title_id))
    return false;
  for (const std::string &exact : exact_) {
    if (exact == title_id)
      return true;
  }
  for (const std::string &prefix : prefixes_) {
    if (title_id.starts_with(prefix))
      return true;
  }
  return false;
}

LoadResult SprxLoader::load(const LoadRequest &request) noexcept {
  static std::mutex load_mutex;
  std::lock_guard<std::mutex> lock(load_mutex);

  const auto reject = [&](LoadStatus status) noexcept {
    return failure(status, request.pid);
  };

  if (request.pid <= 1 || request.path.empty())
    return reject(LoadStatus::InvalidArgument);
  if (!valid_title_id(request.title_id) ||
      !allowlist_.allows(request.title_id))
    return reject(LoadStatus::PolicyDenied);
  if (request.options.timeout_ms == 0 || request.options.poll_ms == 0 ||
      request.options.max_attempts == 0 ||
      request.options.max_attempts > kMaxLoadAttempts ||
      request.options.poll_ms > request.options.timeout_ms)
    return reject(LoadStatus::InvalidArgument);
  if (request.path.front() != '/' || request.path.size() >= PATH_MAX ||
      request.path.find('\0') != std::string_view::npos ||
      has_parent_component(request.path))
    return reject(LoadStatus::InvalidPath);

  std::string canonical_path;
  if (!canonicalize_file(request.path, &canonical_path))
    return reject(LoadStatus::CanonicalizeFailed);

  const std::string_view module_name = basename_of(canonical_path);
  if (module_name.empty() || module_name.size() > kMaxModuleNameLength ||
      (!ends_with_ci(module_name, ".sprx") &&
       !ends_with_ci(module_name, ".prx")))
    return reject(LoadStatus::InvalidPath);

  ModuleInfo loaded;
  if (runtime_.find_loaded(request.pid, module_name, &loaded)) {
    LoadResult result = failure(LoadStatus::AlreadyLoaded, request.pid);
    result.module_handle = loaded.handle;
    result.attempts = 1;
    return result;
  }

  LoadResult last = failure(LoadStatus::RemoteError, request.pid);
  for (uint32_t attempt = 1; attempt <= request.options.max_attempts;
       ++attempt) {
    const AccessResult prepared =
        access_policy_.prepare(request.pid, request.title_id);
    if (!prepared.allowed()) {
      last = failure(prepared.status == AccessStatus::Denied
                         ? LoadStatus::PolicyDenied
                         : LoadStatus::AccessPrepareFailed,
                     request.pid);
      last.attempts = attempt;
      break;
    }

    last = runtime_.load(request.pid, canonical_path, module_name,
                         request.options);
    last.attempts = attempt;
    const AccessResult restored =
        access_policy_.restore(request.pid, request.title_id);
    if (!restored.allowed()) {
      last.status = LoadStatus::AccessRestoreFailed;
      break;
    }

    if (last.succeeded() || !is_retryable(last.status) || !last.cleanup_ok)
      break;
    if (attempt < request.options.max_attempts) {
      const uint64_t delay_us =
          static_cast<uint64_t>(request.options.retry_delay_ms) * 1000ULL;
      if (delay_us != 0)
        usleep(static_cast<useconds_t>(
            std::min<uint64_t>(delay_us, kMaxRetryDelayUs)));
    }
  }

  if (!last.succeeded() && is_retryable(last.status) &&
      last.attempts >= request.options.max_attempts) {
    const LoadStatus cause = last.status;
    last.status = LoadStatus::RetryExhausted;
    last.underlying_status = cause;
  } else {
    last.underlying_status = last.status;
  }
  return last;
}

}
