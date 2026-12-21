/* Copyright (C) 2025 OnionHEN / LightningMods */

#include "app_lifecycle_runtime.hpp"
#include "daemon_ops.hpp"
#include "globalconf.hpp"
#include "onion_cjson.hpp"

#include <aniketos/app_jailbreak_policy.hpp>
#include <aniketos/app_lifecycle.hpp>
#include <aniketos/big_app_collect_policy.hpp>
#include <aniketos/platform.h>
#include <aniketos/proc_query.h>
#include <aniketos/settings.hpp>

#include <atomic>
#include <cerrno>
#include <chrono>
#include <climits>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <vector>

#include <fcntl.h>
#include <pthread.h>
#include <sys/event.h>
#include <sys/stat.h>
#include <unistd.h>

struct app_info_t {
  uint32_t app_id;
  uint64_t unknown1;
  char title_id[14];
  char unknown2[0x3c];
};

extern "C" {
#include <ps5/kernel.h>

int sceKernelGetAppInfo(pid_t pid, app_info_t *info);
int sceKernelGetProcessName(int pid, char *name);
}

namespace {

pthread_mutex_t app_jailbreak_control_lock = PTHREAD_MUTEX_INITIALIZER;
std::atomic_bool app_jailbreak_listener_enabled{false};
int app_jailbreak_control_write_fd = -1;

pthread_mutex_t lifecycle_control_lock = PTHREAD_MUTEX_INITIALIZER;
int lifecycle_control_write_fd = -1;

enum class LifecycleControlMessage : char {
  Stop = 'S',
};

enum class RuntimeControlMessage : char {
  Rebuild = 'R',
  Lifecycle = 'L',
};

enum class AppJailbreakCommandType {
  BigAppStarted,
  BigAppExited,
};

struct AppJailbreakCommand {
  AppJailbreakCommandType type = AppJailbreakCommandType::BigAppStarted;
  pid_t pid = -1;
  std::string title_id;
  std::mutex completion_mutex;
  std::condition_variable completion_ready;
  bool completed = false;
  bool success = false;
};

struct RuntimeControlMessages {
  bool rebuild_requested = false;
  bool lifecycle_requested = false;
};

std::mutex app_jailbreak_commands_mutex;
std::deque<std::shared_ptr<AppJailbreakCommand>> app_jailbreak_commands;

constexpr auto kAppJailbreakCommandTimeout = std::chrono::seconds(2);
constexpr auto kAppJailbreakStartupTimeout = std::chrono::seconds(2);

aniketos::lifecycle::RuntimeStartupGate app_jailbreak_startup;
std::atomic_bool app_jailbreak_start_cancelled{false};

bool has_pending_app_jailbreak_commands() {
  std::lock_guard<std::mutex> lock(app_jailbreak_commands_mutex);
  return !app_jailbreak_commands.empty();
}

constexpr uint64_t kJailbreakAuthId = 0x4801000000000013ull;
constexpr size_t kMaxRequestBytes = 4096;
constexpr int kProcResolveAttempts = 3;
constexpr useconds_t kProcResolveUsleep = 30 * 1000;
constexpr const char *kMountRoot = "/mnt";
constexpr const char *kSandboxRoot = "/mnt/sandbox";
constexpr const char *kJailbreakRequestNames[] = {
    "etahen_jailbreak",
    "onionhen_jailbreak",
};
constexpr const char *kShellUiTitleId = "NPXS40087";
constexpr const char *kShellUiProcessName = "SceShellUI";
constexpr uintptr_t kReconcileBurstTimerIdent = 1;
constexpr uintptr_t kReconcileFallbackTimerIdent = 2;

struct ExecIdentity {
  char process_name[64] {};
  int name_rc = -1;
  app_info_t info {};
  int app_info_rc = -1;
  std::string tid;
};

ExecIdentity read_exec_identity(pid_t pid) {
  ExecIdentity id;
  id.name_rc = sceKernelGetProcessName(pid, id.process_name);
  id.app_info_rc = sceKernelGetAppInfo(pid, &id.info);
  if (id.app_info_rc == 0) {
    char title_id[sizeof(id.info.title_id) + 1] = {};
    std::memcpy(title_id, id.info.title_id, sizeof(id.info.title_id));
    id.tid = title_id;
  }
  return id;
}

bool identity_is_shellui(const ExecIdentity &id) {
  if (id.name_rc == 0)
    return std::strcmp(id.process_name, kShellUiProcessName) == 0;
  return id.app_info_rc == 0 && id.tid == kShellUiTitleId;
}

int read_process_uid(pid_t pid) {
  if (kernel_get_proc(pid) == 0)
    return -1;
  return static_cast<int>(kernel_get_ucred_uid(pid));
}

bool apply_jailbreak_privileges(pid_t pid) {
  static const uint8_t kFullCaps[16] = {
      0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
      0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
  };

  if (kernel_get_proc(pid) == 0)
    return false;

  if (kernel_set_ucred_uid(pid, 0) != 0)
    return false;
  (void)kernel_set_ucred_ruid(pid, 0);
  (void)kernel_set_ucred_svuid(pid, 0);
  (void)kernel_set_ucred_rgid(pid, 0);

  const intptr_t ucred = kernel_get_proc_ucred(pid);
  if (ucred) {
    const uint32_t ngroups = 0;
    (void)kernel_copyin(&ngroups, ucred + 0x10, sizeof(ngroups));
  }

  if (kernel_set_ucred_authid(pid, kJailbreakAuthId) != 0)
    return false;
  if (kernel_set_ucred_caps(pid, kFullCaps) != 0)
    return false;

  uint8_t attrs[32] = {};
  if (kernel_get_ucred_attrs(pid, attrs) != 0)
    return false;
  attrs[3] = 0x80;
  if (kernel_set_ucred_attrs(pid, attrs) != 0)
    return false;

  const intptr_t root = kernel_get_root_vnode();
  if (root == 0)
    return false;
  if (kernel_set_proc_rootdir(pid, root) != 0)
    return false;
  if (kernel_set_proc_jaildir(pid, root) != 0)
    return false;

  return kernel_get_ucred_uid(pid) == 0;
}

bool path_is_directory(const std::string &path) {
  struct stat st {};
  return stat(path.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}

bool path_is_within(const std::string &path, const std::string &root) {
  return path == root ||
         (path.size() > root.size() &&
          path.compare(0, root.size(), root) == 0 &&
          path[root.size()] == '/');
}

enum class WatchKind {
  MountRoot,
  SandboxRoot,
  SlotDirectory,
  DownloadDirectory,
  RequestFile,
};

struct VnodeWatch {
  int fd = -1;
  WatchKind kind = WatchKind::MountRoot;
  std::string path;
  std::string tid;
  std::string slot_path;
};

struct TrackedApp {
  std::set<pid_t> pids;
};

struct TrackedBigApp {
  uint32_t app_id = 0;
  std::string title_id;
};

class SceSysCoreAppLifecycleCollector {
public:
  bool has_tracked() const { return !big_apps_.empty(); }

  bool running_app_is_tracked() const {
    std::string title_id;
    int app_id = -1;
    if (big_apps_.empty() || !Get_Running_App_TID(title_id, app_id))
      return false;
    for (const auto &entry : big_apps_) {
      if (entry.second.app_id == static_cast<uint32_t>(app_id))
        return true;
    }
    return false;
  }

  bool try_publish_started(pid_t exec_pid, const ExecIdentity *id) {
    std::string current_title_id;
    int current_app_id = -1;
    const bool query_ok = Get_Running_App_TID(current_title_id, current_app_id);
    const pid_t running_pid = query_ok ? get_game_pid() : -1;

    aniketos::lifecycle::ExecSnapshot exec;
    exec.pid = exec_pid;
    if (id != nullptr) {
      exec.app_info_rc = id->app_info_rc;
      exec.app_id = id->info.app_id;
      exec.title_id = id->tid;
      exec.already_tracked = exec_pid > 1 && big_apps_.count(exec_pid) != 0;
    }

    aniketos::lifecycle::RunningBigAppSnapshot running;
    running.query_ok = query_ok;
    running.pid = running_pid;
    running.app_id = current_app_id;
    running.title_id = current_title_id;
    const bool running_tracked =
        running_pid > 1 && big_apps_.count(running_pid) != 0;

    const aniketos::lifecycle::BigAppCollectDecision decision =
        aniketos::lifecycle::decide_big_app_started(exec, running,
                                                    running_tracked);
    if (decision.action !=
        aniketos::lifecycle::BigAppCollectAction::PublishStarted)
      return false;

    if (!aniketos::daemon::app_lifecycle::publish_big_app_started(
            decision.pid, decision.app_id, decision.title_id))
      return false;

    big_apps_[decision.pid] =
        TrackedBigApp{decision.app_id, std::string(decision.title_id)};
    return true;
  }

  bool on_exit(pid_t pid) {
    const auto found = big_apps_.find(pid);
    if (found == big_apps_.end())
      return false;

    const TrackedBigApp app = found->second;
    big_apps_.erase(found);
    if (!aniketos::daemon::app_lifecycle::publish_big_app_exited(
            pid, app.app_id, app.title_id))
      return false;
    return true;
  }

private:
  std::map<pid_t, TrackedBigApp> big_apps_;
};

class SceSysCoreAppLifecycleListener {
public:
  explicit SceSysCoreAppLifecycleListener(int control_read_fd)
      : control_read_fd_(control_read_fd) {}

  ~SceSysCoreAppLifecycleListener() {
    if (kq_ >= 0)
      close(kq_);
  }

  void run() {
    if (!start())
      return;

    struct kevent events[16];
    while (!g_stack_shutting_down.load(std::memory_order_acquire)) {
      const int count = kevent(kq_, nullptr, 0, events,
                               sizeof(events) / sizeof(events[0]), nullptr);
      if (count < 0) {
        if (errno == EINTR)
          continue;
        return;
      }

      for (int index = 0; index < count; ++index) {
        const struct kevent &event = events[index];
        if (event.filter == EVFILT_READ &&
            event.ident == static_cast<uintptr_t>(control_read_fd_)) {
          drain_control_pipe();
          return;
        }
        if (event.flags & EV_ERROR)
          continue;
        if (event.filter == EVFILT_TIMER) {
          handle_reconcile_timer(event);
          continue;
        }
        if (event.filter == EVFILT_PROC && !handle_process_event(event))
          return;
      }
    }
  }

private:
  bool start() {
    kq_ = kqueue();
    if (kq_ < 0)
      return false;

    struct kevent event;
    EV_SET(&event, static_cast<uintptr_t>(control_read_fd_), EVFILT_READ,
           EV_ADD | EV_ENABLE | EV_CLEAR, 0, 0, nullptr);
    if (kevent(kq_, &event, 1, nullptr, 0, nullptr) != 0)
      return false;

    syscore_pid_ = aniketos_find_pid("SceSysCore.elf");
    if (syscore_pid_ <= 0)
      return false;

    EV_SET(&event, static_cast<uintptr_t>(syscore_pid_), EVFILT_PROC,
           EV_ADD | EV_ENABLE | EV_CLEAR,
           NOTE_FORK | NOTE_EXEC | NOTE_TRACK, 0, nullptr);
    if (kevent(kq_, &event, 1, nullptr, 0, nullptr) != 0)
      return false;

    EV_SET(&event, kReconcileFallbackTimerIdent, EVFILT_TIMER,
           EV_ADD | EV_ENABLE, 0, aniketos::lifecycle::kBigAppReconcileFallbackMs,
           nullptr);
    (void)kevent(kq_, &event, 1, nullptr, 0, nullptr);
    return true;
  }

  void drain_control_pipe() const {
    char buffer[64];
    for (;;) {
      const ssize_t count = read(control_read_fd_, buffer, sizeof(buffer));
      if (count < 0 && errno == EINTR)
        continue;
      if (count <= 0)
        break;
    }
  }

  bool handle_process_event(const struct kevent &event) {
    const pid_t pid = static_cast<pid_t>(event.ident);

    bool spawn_activity = false;
    if (event.fflags & NOTE_EXEC) {
      const ExecIdentity id = read_exec_identity(pid);
      if (identity_is_shellui(id))
        toolbox_on_new_shellui(pid);
      spawn_activity = true;
      if (collector_.try_publish_started(pid, &id))
        disarm_burst_timer();
    } else if (event.fflags & (NOTE_FORK | NOTE_CHILD)) {
      spawn_activity = true;
      if (collector_.try_publish_started(pid, nullptr))
        disarm_burst_timer();
    }

    if (event.fflags & NOTE_EXIT) {
      if (aniketos::lifecycle::ProcessExitPolicy::should_stop_listener(
              syscore_pid_, pid))
        return false;
      (void)collector_.on_exit(pid);
    }

    if (spawn_activity && !collector_.has_tracked())
      arm_burst_timer(true);
    return true;
  }

  void handle_reconcile_timer(const struct kevent &event) {
    if (event.ident == kReconcileFallbackTimerIdent &&
        collector_.running_app_is_tracked())
      return;
    if (collector_.try_publish_started(-1, nullptr)) {
      disarm_burst_timer();
      return;
    }
    if (event.ident == kReconcileBurstTimerIdent)
      arm_burst_timer(false);
  }

  void arm_burst_timer(bool restart) {
    if (kq_ < 0)
      return;
    if (restart)
      burst_index_ = 0;
    if (burst_index_ >= aniketos::lifecycle::kBigAppReconcileBurstCount)
      return;

    struct kevent event;
    EV_SET(&event, kReconcileBurstTimerIdent, EVFILT_TIMER,
           EV_ADD | EV_ENABLE | EV_ONESHOT, 0,
           aniketos::lifecycle::kBigAppReconcileBurstMs[burst_index_], nullptr);
    if (kevent(kq_, &event, 1, nullptr, 0, nullptr) != 0)
      return;
    ++burst_index_;
  }

  void disarm_burst_timer() {
    burst_index_ = aniketos::lifecycle::kBigAppReconcileBurstCount;
    if (kq_ < 0)
      return;
    struct kevent event;
    EV_SET(&event, kReconcileBurstTimerIdent, EVFILT_TIMER, EV_DELETE, 0, 0,
           nullptr);
    (void)kevent(kq_, &event, 1, nullptr, 0, nullptr);
  }

  int control_read_fd_ = -1;
  int kq_ = -1;
  pid_t syscore_pid_ = -1;
  int burst_index_ = aniketos::lifecycle::kBigAppReconcileBurstCount;
  SceSysCoreAppLifecycleCollector collector_;
};

class AppJailbreakRuntime {
public:
  explicit AppJailbreakRuntime(int control_read_fd)
      : control_read_fd_(control_read_fd) {}

  ~AppJailbreakRuntime() {
    close_vnode_watches();
    if (kq_ >= 0)
      close(kq_);
  }

  void run() {
    struct kevent events[16];
    while (!g_stack_shutting_down.load(std::memory_order_acquire) &&
           !app_jailbreak_start_cancelled.load(std::memory_order_acquire)) {
      const int count = kevent(kq_, nullptr, 0, events,
                               sizeof(events) / sizeof(events[0]), nullptr);
      if (count < 0) {
        if (errno == EINTR)
          continue;
        break;
      }

      for (int index = 0; index < count; ++index) {
        const struct kevent &event = events[index];
        if (event.filter == EVFILT_READ &&
            event.ident == static_cast<uintptr_t>(control_read_fd_)) {
          const RuntimeControlMessages messages = drain_control_pipe();
          if (g_stack_shutting_down.load(std::memory_order_acquire) ||
              app_jailbreak_start_cancelled.load(std::memory_order_acquire))
            return;
          if (messages.rebuild_requested && !rebuild())
            return;
          if (messages.lifecycle_requested ||
              has_pending_app_jailbreak_commands())
            process_app_jailbreak_commands();
          if (messages.rebuild_requested)
            break;
          continue;
        }

        if (event.flags & EV_ERROR)
          continue;

        if (event.filter == EVFILT_PROC)
          handle_process_exit(event);
        else if (event.filter == EVFILT_VNODE)
          handle_vnode_event(event);
      }
    }
  }

  bool initialize() { return rebuild(); }

private:
  bool install_control_watch(int kq) const {
    struct kevent event;
    EV_SET(&event, static_cast<uintptr_t>(control_read_fd_), EVFILT_READ,
           EV_ADD | EV_ENABLE | EV_CLEAR, 0, 0, nullptr);
    return kevent(kq, &event, 1, nullptr, 0, nullptr) == 0;
  }

  bool rebuild() {
    const int new_kq = kqueue();
    if (new_kq < 0)
      return false;
    if (!install_control_watch(new_kq)) {
      close(new_kq);
      return false;
    }

    close_vnode_watches();
    if (kq_ >= 0)
      close(kq_);
    kq_ = new_kq;
    pid_to_tid_.clear();
    active_apps_.clear();
    settings_ = g_settings.snapshot();
    if (app_jailbreak_listener_enabled.load(std::memory_order_acquire) &&
        settings_.app_jailbreak_enabled) {
      std::string title_id;
      int app_id = -1;
      if (Get_Running_App_TID(title_id, app_id)) {
        const pid_t pid = get_game_pid();
        if (pid > 1)
          (void)track_app_process(pid, title_id);
      }
    }
    return true;
  }

  RuntimeControlMessages drain_control_pipe() const {
    RuntimeControlMessages messages;
    char buffer[64];
    for (;;) {
      const ssize_t count = read(control_read_fd_, buffer, sizeof(buffer));
      if (count < 0 && errno == EINTR)
        continue;
      if (count <= 0)
        break;
      for (ssize_t index = 0; index < count; ++index) {
        switch (static_cast<RuntimeControlMessage>(buffer[index])) {
        case RuntimeControlMessage::Rebuild:
          messages.rebuild_requested = true;
          break;
        case RuntimeControlMessage::Lifecycle:
          messages.lifecycle_requested = true;
          break;
        }
      }
    }
    return messages;
  }

  void handle_process_exit(const struct kevent &event) {
    const pid_t pid = static_cast<pid_t>(event.ident);
    if (event.fflags & NOTE_EXIT)
      remove_app_process(pid);
  }

  void process_app_jailbreak_commands() {
    for (;;) {
      std::shared_ptr<AppJailbreakCommand> command;
      {
        std::lock_guard<std::mutex> lock(app_jailbreak_commands_mutex);
        if (app_jailbreak_commands.empty())
          return;
        command = std::move(app_jailbreak_commands.front());
        app_jailbreak_commands.pop_front();
      }

      bool success = false;
      switch (command->type) {
      case AppJailbreakCommandType::BigAppStarted:
        success = process_big_app_started(command->pid, command->title_id);
        break;
      case AppJailbreakCommandType::BigAppExited:
        remove_app_process(command->pid);
        success = true;
        break;
      }

      {
        std::lock_guard<std::mutex> lock(command->completion_mutex);
        command->success = success;
        command->completed = true;
      }
      command->completion_ready.notify_one();
    }
  }

  bool process_big_app_started(pid_t pid, const std::string &title_id) {
    if (!app_jailbreak_listener_enabled.load(std::memory_order_acquire) ||
        !settings_.app_jailbreak_enabled)
      return true;
    return track_app_process(pid, title_id);
  }

  bool track_app_process(pid_t pid, const std::string &tid) {
    if (pid <= 1 || pid_to_tid_.find(pid) != pid_to_tid_.end())
      return true;

    const bool whitelisted =
        !tid.empty() &&
        aniketos::app_jailbreak::is_whitelisted(
            tid, settings_.app_jailbreak_allowlist);
    if (!whitelisted)
      return true;

    struct kevent event;
    EV_SET(&event, static_cast<uintptr_t>(pid), EVFILT_PROC,
           EV_ADD | EV_ENABLE | EV_CLEAR, NOTE_EXIT, 0, nullptr);
    if (kevent(kq_, &event, 1, nullptr, 0, nullptr) != 0)
      return false;

    TrackedApp &app = active_apps_[tid];
    const bool first_process = app.pids.empty();
    app.pids.insert(pid);
    pid_to_tid_[pid] = tid;

    if (first_process) {
      ensure_sandbox_root_watch();
      discover_slots(tid);
    }
    return true;
  }

  void remove_app_process(pid_t pid) {
    const auto pid_it = pid_to_tid_.find(pid);
    if (pid_it == pid_to_tid_.end())
      return;
    const std::string tid = pid_it->second;
    pid_to_tid_.erase(pid_it);

    const auto app_it = active_apps_.find(tid);
    if (app_it == active_apps_.end())
      return;
    app_it->second.pids.erase(pid);
    if (!app_it->second.pids.empty())
      return;

    active_apps_.erase(app_it);
    remove_tid_watches(tid);
    if (active_apps_.empty())
      close_vnode_watches();
  }

  bool add_vnode_watch(WatchKind kind, const std::string &path,
                       const std::string &tid = {},
                       const std::string &slot_path = {}) {
    if (path_to_fd_.find(path) != path_to_fd_.end())
      return true;

    const bool is_directory = kind != WatchKind::RequestFile;
    int flags = O_RDONLY | O_NONBLOCK;
    if (is_directory)
      flags |= O_DIRECTORY;
    const int fd = open(path.c_str(), flags);
    if (fd < 0)
      return false;

    const uint32_t vnode_flags =
        is_directory
            ? NOTE_WRITE | NOTE_EXTEND | NOTE_ATTRIB | NOTE_DELETE |
                  NOTE_RENAME | NOTE_REVOKE
            : NOTE_WRITE | NOTE_EXTEND | NOTE_CLOSE_WRITE | NOTE_DELETE |
                  NOTE_RENAME | NOTE_REVOKE;
    struct kevent event;
    EV_SET(&event, static_cast<uintptr_t>(fd), EVFILT_VNODE,
           EV_ADD | EV_ENABLE | EV_CLEAR, vnode_flags, 0, nullptr);
    if (kevent(kq_, &event, 1, nullptr, 0, nullptr) != 0) {
      close(fd);
      return false;
    }

    vnode_watches_.emplace(fd, VnodeWatch{fd, kind, path, tid, slot_path});
    path_to_fd_.emplace(path, fd);
    return true;
  }

  void remove_vnode_watch(int fd) {
    const auto it = vnode_watches_.find(fd);
    if (it == vnode_watches_.end())
      return;
    path_to_fd_.erase(it->second.path);
    close(it->second.fd);
    vnode_watches_.erase(it);
  }

  void remove_watch_tree(const std::string &root) {
    std::vector<int> remove;
    for (const auto &entry : vnode_watches_) {
      if (path_is_within(entry.second.path, root))
        remove.push_back(entry.first);
    }
    for (const int fd : remove)
      remove_vnode_watch(fd);
  }

  void remove_tid_watches(const std::string &tid) {
    std::vector<int> remove;
    for (const auto &entry : vnode_watches_) {
      if (entry.second.tid == tid)
        remove.push_back(entry.first);
    }
    for (const int fd : remove)
      remove_vnode_watch(fd);
  }

  void close_vnode_watches() {
    for (const auto &entry : vnode_watches_)
      close(entry.second.fd);
    vnode_watches_.clear();
    path_to_fd_.clear();
  }

  void ensure_sandbox_root_watch() {
    if (active_apps_.empty())
      return;
    if (path_is_directory(kSandboxRoot)) {
      const auto mount_it = path_to_fd_.find(kMountRoot);
      if (mount_it != path_to_fd_.end())
        remove_vnode_watch(mount_it->second);
      (void)add_vnode_watch(WatchKind::SandboxRoot, kSandboxRoot);
      return;
    }

    remove_watch_tree(kSandboxRoot);
    (void)add_vnode_watch(WatchKind::MountRoot, kMountRoot);
  }

  void discover_all_slots() {
    ensure_sandbox_root_watch();
    if (path_to_fd_.find(kSandboxRoot) == path_to_fd_.end())
      return;
    for (const auto &entry : active_apps_)
      discover_slots(entry.first);
  }

  void discover_slots(const std::string &tid) {
    if (active_apps_.find(tid) == active_apps_.end() ||
        !path_is_directory(kSandboxRoot))
      return;

    for (int slot = 0; slot <= 50; ++slot) {
      char slot_suffix[5];
      snprintf(slot_suffix, sizeof(slot_suffix), "_%03d", slot);
      const std::string slot_path =
          std::string(kSandboxRoot) + "/" + tid + slot_suffix;
      if (!path_is_directory(slot_path))
        continue;
      (void)add_vnode_watch(WatchKind::SlotDirectory, slot_path, tid,
                            slot_path);
      ensure_download_watch(tid, slot_path);
    }
  }

  void ensure_download_watch(const std::string &tid,
                             const std::string &slot_path) {
    if (active_apps_.find(tid) == active_apps_.end())
      return;
    const std::string download_path = slot_path + "/download0";
    if (!path_is_directory(download_path)) {
      remove_watch_tree(download_path);
      return;
    }
    (void)add_vnode_watch(WatchKind::DownloadDirectory, download_path, tid,
                          slot_path);
    ensure_request_watches(tid, slot_path);
  }

  void ensure_request_watches(const std::string &tid,
                              const std::string &slot_path) {
    const std::string download_path = slot_path + "/download0";
    for (const char *name : kJailbreakRequestNames) {
      const std::string request_path = download_path + "/" + name;
      if (path_to_fd_.find(request_path) != path_to_fd_.end())
        continue;
      struct stat st {};
      if (stat(request_path.c_str(), &st) != 0 || !S_ISREG(st.st_mode))
        continue;
      if (!add_vnode_watch(WatchKind::RequestFile, request_path, tid,
                           slot_path))
        continue;
      const int request_fd = path_to_fd_[request_path];
      if (process_request(request_fd))
        remove_vnode_watch(request_fd);
    }
  }

  void handle_vnode_event(const struct kevent &event) {
    const int fd = static_cast<int>(event.ident);
    const auto it = vnode_watches_.find(fd);
    if (it == vnode_watches_.end())
      return;
    const VnodeWatch watch = it->second;
    const bool invalidated =
        (event.fflags & (NOTE_DELETE | NOTE_RENAME | NOTE_REVOKE)) != 0;

    switch (watch.kind) {
    case WatchKind::MountRoot:
      discover_all_slots();
      break;
    case WatchKind::SandboxRoot:
      if (invalidated)
        remove_watch_tree(kSandboxRoot);
      discover_all_slots();
      break;
    case WatchKind::SlotDirectory:
      if (invalidated) {
        remove_watch_tree(watch.path);
        discover_slots(watch.tid);
      } else {
        ensure_download_watch(watch.tid, watch.slot_path);
      }
      break;
    case WatchKind::DownloadDirectory:
      if (invalidated) {
        remove_watch_tree(watch.path);
        ensure_download_watch(watch.tid, watch.slot_path);
      } else {
        ensure_request_watches(watch.tid, watch.slot_path);
      }
      break;
    case WatchKind::RequestFile:
      if (invalidated) {
        remove_vnode_watch(fd);
        ensure_request_watches(watch.tid, watch.slot_path);
      } else if (event.fflags &
                 (NOTE_WRITE | NOTE_EXTEND | NOTE_CLOSE_WRITE)) {
        if (process_request(fd))
          remove_vnode_watch(fd);
      }
      break;
    }
  }

  bool read_request(int fd, std::string *body, bool *too_large) const {
    *too_large = false;
    struct stat st {};
    if (fstat(fd, &st) != 0 || st.st_size <= 0)
      return false;
    if (static_cast<uint64_t>(st.st_size) > kMaxRequestBytes) {
      *too_large = true;
      return false;
    }
    if (lseek(fd, 0, SEEK_SET) < 0)
      return false;

    body->assign(static_cast<size_t>(st.st_size), '\0');
    size_t offset = 0;
    while (offset < body->size()) {
      const ssize_t count =
          read(fd, body->data() + offset, body->size() - offset);
      if (count < 0 && errno == EINTR)
        continue;
      if (count <= 0)
        return false;
      offset += static_cast<size_t>(count);
    }
    return true;
  }

  pid_t parse_request_pid(const cJSON *root) const {
    const cJSON *value = onion_cjson::item(root, "PID");
    if (cJSON_IsNumber(value)) {
      if (value->valuedouble != static_cast<double>(value->valueint) ||
          value->valueint <= 1)
        return -1;
      return static_cast<pid_t>(value->valueint);
    }
    if (!cJSON_IsString(value) || value->valuestring == nullptr)
      return -1;

    errno = 0;
    char *end = nullptr;
    const long parsed = std::strtol(value->valuestring, &end, 10);
    if (errno != 0 || end == value->valuestring || *end != '\0' ||
        parsed <= 1 || parsed > INT_MAX)
      return -1;
    return static_cast<pid_t>(parsed);
  }

  bool clear_request(const std::string &path) const {
    if (unlink(path.c_str()) != 0 && errno != ENOENT)
      return false;
    return true;
  }

  bool process_request(int fd) {
    const auto watch_it = vnode_watches_.find(fd);
    if (watch_it == vnode_watches_.end())
      return false;
    const std::string path = watch_it->second.path;
    const std::string tid = watch_it->second.tid;

    std::string body;
    bool too_large = false;
    if (!read_request(fd, &body, &too_large)) {
      if (too_large)
        return clear_request(path);
      return false;
    }

    onion_cjson::Root json(body);
    if (!json)
      return false;

    const pid_t target_pid = parse_request_pid(json.get());
    if (target_pid <= 1)
      return clear_request(path);

    const aniketos::Settings current = g_settings.snapshot();
    if (!app_jailbreak_listener_enabled.load(std::memory_order_acquire) ||
        !current.app_jailbreak_enabled ||
        active_apps_.find(tid) == active_apps_.end() ||
        !aniketos::app_jailbreak::is_whitelisted(
            tid, current.app_jailbreak_allowlist))
      return false;

    if (!isProcessAlive(target_pid))
      return clear_request(path);
    if (KERNEL_ADDRESS_ALLPROC == 0)
      return clear_request(path);

    bool ok = false;
    for (int attempt = 1; attempt <= kProcResolveAttempts && !ok; ++attempt) {
      if (kernel_get_proc(target_pid) == 0) {
        if (!isProcessAlive(target_pid))
          break;
        if (attempt < kProcResolveAttempts)
          usleep(kProcResolveUsleep);
        continue;
      }
      if (!app_jailbreak_listener_enabled.load(std::memory_order_acquire))
        return false;
      ok = apply_jailbreak_privileges(target_pid);
      break;
    }

    const int uid_after = read_process_uid(target_pid);
    if (ok && uid_after == 0 && current.debug_app_jb_msg) {
      aniketos_notify(true, "notify.jailbreak.granted",
                      static_cast<int>(target_pid));
    }

    return clear_request(path);
  }

  int control_read_fd_ = -1;
  int kq_ = -1;
  aniketos::Settings settings_ {};
  std::map<int, VnodeWatch> vnode_watches_;
  std::map<std::string, int> path_to_fd_;
  std::map<pid_t, std::string> pid_to_tid_;
  std::map<std::string, TrackedApp> active_apps_;
};

bool write_control_message(int fd, char message) {
  for (;;) {
    const ssize_t count = write(fd, &message, sizeof(message));
    if (count == static_cast<ssize_t>(sizeof(message)))
      return true;
    if (count < 0 && errno == EINTR)
      continue;
    return count < 0 && errno == EAGAIN;
  }
}

bool enqueue_app_jailbreak_command(AppJailbreakCommandType type, pid_t pid,
                                   const char *title_id) {
  if (pid <= 1 || title_id == nullptr || title_id[0] == '\0' ||
      g_stack_shutting_down.load(std::memory_order_acquire))
    return false;

  auto command = std::make_shared<AppJailbreakCommand>();
  command->type = type;
  command->pid = pid;
  command->title_id = title_id;
  {
    std::lock_guard<std::mutex> lock(app_jailbreak_commands_mutex);
    app_jailbreak_commands.push_back(command);
  }

  bool queued_wake = false;
  pthread_mutex_lock(&app_jailbreak_control_lock);
  if (app_jailbreak_control_write_fd >= 0) {
    queued_wake = write_control_message(
        app_jailbreak_control_write_fd,
        static_cast<char>(RuntimeControlMessage::Lifecycle));
  }
  pthread_mutex_unlock(&app_jailbreak_control_lock);

  if (!queued_wake) {
    std::lock_guard<std::mutex> lock(app_jailbreak_commands_mutex);
    for (auto it = app_jailbreak_commands.begin();
         it != app_jailbreak_commands.end(); ++it) {
      if (*it == command) {
        app_jailbreak_commands.erase(it);
        break;
      }
    }
    return false;
  }

  std::unique_lock<std::mutex> lock(command->completion_mutex);
  if (!command->completion_ready.wait_for(
          lock, kAppJailbreakCommandTimeout,
          [&command] { return command->completed; }))
    return false;
  return command->success;
}

void cancel_pending_app_jailbreak_commands() {
  std::deque<std::shared_ptr<AppJailbreakCommand>> pending;
  {
    std::lock_guard<std::mutex> lock(app_jailbreak_commands_mutex);
    pending.swap(app_jailbreak_commands);
  }
  for (const auto &command : pending) {
    {
      std::lock_guard<std::mutex> lock(command->completion_mutex);
      command->success = false;
      command->completed = true;
    }
    command->completion_ready.notify_one();
  }
}

bool set_nonblocking_close_on_exec(int fd) {
  const int status_flags = fcntl(fd, F_GETFL, 0);
  const int descriptor_flags = fcntl(fd, F_GETFD, 0);
  return status_flags >= 0 && descriptor_flags >= 0 &&
         fcntl(fd, F_SETFL, status_flags | O_NONBLOCK) == 0 &&
         fcntl(fd, F_SETFD, descriptor_flags | FD_CLOEXEC) == 0;
}

}

bool app_jailbreak_elevate_pid(pid_t pid) {
  if (pid <= 1 || !isProcessAlive(pid))
    return false;
  if (read_process_uid(pid) == 0)
    return true;
  return apply_jailbreak_privileges(pid);
}

void app_lifecycle_listener_stop() {
  pthread_mutex_lock(&lifecycle_control_lock);
  if (lifecycle_control_write_fd >= 0) {
    (void)write_control_message(
        lifecycle_control_write_fd,
        static_cast<char>(LifecycleControlMessage::Stop));
  }
  pthread_mutex_unlock(&lifecycle_control_lock);
}

void *app_lifecycle_listener_thread(void *args) noexcept {
  (void)args;
  int control_pipe[2] = {-1, -1};
  if (pipe(control_pipe) != 0 ||
      !set_nonblocking_close_on_exec(control_pipe[0]) ||
      !set_nonblocking_close_on_exec(control_pipe[1])) {
    if (control_pipe[0] >= 0)
      close(control_pipe[0]);
    if (control_pipe[1] >= 0)
      close(control_pipe[1]);
    return nullptr;
  }

  pthread_mutex_lock(&lifecycle_control_lock);
  lifecycle_control_write_fd = control_pipe[1];
  pthread_mutex_unlock(&lifecycle_control_lock);

  {
    SceSysCoreAppLifecycleListener listener(control_pipe[0]);
    listener.run();
  }

  pthread_mutex_lock(&lifecycle_control_lock);
  if (lifecycle_control_write_fd == control_pipe[1])
    lifecycle_control_write_fd = -1;
  close(control_pipe[1]);
  pthread_mutex_unlock(&lifecycle_control_lock);
  close(control_pipe[0]);
  return nullptr;
}

void app_jailbreak_set_enabled(bool enabled) {
  (void)app_jailbreak_listener_enabled.exchange(enabled,
                                                std::memory_order_acq_rel);

  pthread_mutex_lock(&app_jailbreak_control_lock);
  if (app_jailbreak_control_write_fd >= 0) {
    (void)write_control_message(
        app_jailbreak_control_write_fd,
        static_cast<char>(RuntimeControlMessage::Rebuild));
  }
  pthread_mutex_unlock(&app_jailbreak_control_lock);
}

bool app_jailbreak_on_big_app_started(pid_t pid, uint32_t,
                                      const char *title_id) {
  return enqueue_app_jailbreak_command(
      AppJailbreakCommandType::BigAppStarted, pid, title_id);
}

bool app_jailbreak_on_big_app_exited(pid_t pid, uint32_t,
                                     const char *title_id) {
  return enqueue_app_jailbreak_command(
      AppJailbreakCommandType::BigAppExited, pid, title_id);
}

void *fifo_and_dumper_thread(void *args) noexcept {
  (void)args;
  int control_pipe[2] = {-1, -1};
  if (pipe(control_pipe) != 0 ||
      !set_nonblocking_close_on_exec(control_pipe[0]) ||
      !set_nonblocking_close_on_exec(control_pipe[1])) {
    if (control_pipe[0] >= 0)
      close(control_pipe[0]);
    if (control_pipe[1] >= 0)
      close(control_pipe[1]);
    app_jailbreak_startup.signal(
        aniketos::lifecycle::RuntimeStartupStatus::Failed);
    return nullptr;
  }

  pthread_mutex_lock(&app_jailbreak_control_lock);
  app_jailbreak_control_write_fd = control_pipe[1];
  pthread_mutex_unlock(&app_jailbreak_control_lock);

  {
    AppJailbreakRuntime runtime(control_pipe[0]);
    const bool initialized = runtime.initialize();
    if (initialized &&
        !app_jailbreak_start_cancelled.load(std::memory_order_acquire)) {
      app_jailbreak_startup.signal(
          aniketos::lifecycle::RuntimeStartupStatus::Ready);
      runtime.run();
    } else {
      app_jailbreak_startup.signal(
          aniketos::lifecycle::RuntimeStartupStatus::Failed);
    }
  }
  cancel_pending_app_jailbreak_commands();

  pthread_mutex_lock(&app_jailbreak_control_lock);
  if (app_jailbreak_control_write_fd == control_pipe[1])
    app_jailbreak_control_write_fd = -1;
  close(control_pipe[1]);
  pthread_mutex_unlock(&app_jailbreak_control_lock);
  close(control_pipe[0]);

  return nullptr;
}

bool app_jailbreak_runtime_start(pthread_t *thread) {
  if (thread == nullptr)
    return false;
  app_jailbreak_start_cancelled.store(false, std::memory_order_release);
  app_jailbreak_startup.reset();
  if (pthread_create(thread, nullptr, fifo_and_dumper_thread, nullptr) != 0)
    return false;
  const auto startup_status = app_jailbreak_startup.wait_for(
      std::chrono::duration_cast<std::chrono::milliseconds>(
          kAppJailbreakStartupTimeout));
  if (startup_status != aniketos::lifecycle::RuntimeStartupStatus::Ready) {
    app_jailbreak_start_cancelled.store(true, std::memory_order_release);
    pthread_mutex_lock(&app_jailbreak_control_lock);
    if (app_jailbreak_control_write_fd >= 0) {
      (void)write_control_message(
          app_jailbreak_control_write_fd,
          static_cast<char>(RuntimeControlMessage::Rebuild));
    }
    pthread_mutex_unlock(&app_jailbreak_control_lock);
    (void)pthread_join(*thread, nullptr);
    return false;
  }
  return true;
}
