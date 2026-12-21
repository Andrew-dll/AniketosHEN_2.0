/* Copyright (C) 2025 OnionHEN / LightningMods */

#include "daemon_ops.hpp"
#include "daemon_mounts.hpp"
#include "daemon_services.hpp"
#include "aniketos_backend/aniketos_package.hpp"
#include "plugin_ipc_server.hpp"
#include "plugin_manager_runtime.hpp"
#include "app_lifecycle_runtime.hpp"
#include "sprx_plugin_manager_runtime.hpp"
#include <aniketos/boot_safety.h>
#include <aniketos/distribution.h>
#include <aniketos/notify.h>
#include <aniketos/proc_query.h>
#include <aniketos/ready.h>
#include <aniketos/ipc_client.hpp>
#include <aniketos/ipc_server.hpp>
#include <aniketos/system_tmp.h>
#include <msg.hpp>
#include <bt_audio_status.hpp>
#include <atomic>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <dirent.h>
#include <fcntl.h>
#include <limits.h>
#include <pthread.h>
#include <signal.h>
#include <sys/_iovec.h>
#include <sys/stat.h>
#include <unistd.h>

extern "C" {
int nmount(struct iovec *iov, unsigned int niov, int flags);
int sceKernelTerminateProcess(int pid, int *ret);
uintptr_t set_proc_authid(pid_t pid, uintptr_t new_authid);
}

namespace {

struct IovecEntry {
  const void *base;
  size_t length;

  constexpr IovecEntry(const char *text)
      : base(text), length(__builtin_strlen(text) + 1) {}
  constexpr IovecEntry(const char *text, size_t len)
      : base(text), length(len) {}
};

constexpr IovecEntry operator""_iov(const char *text, size_t length) {
  return {text, length + 1};
}

std::atomic<int> g_last_ipc_error{0};

}

bool remount(const char *dev, const char *path, int mount_flags) {
  IovecEntry entries[]{
      "fstype"_iov, "nullfs"_iov, "fspath"_iov, {path},
      "target"_iov, {dev},        "rw"_iov,     {nullptr, 0},
  };
  constexpr size_t entry_count = sizeof(entries) / sizeof(entries[0]);
  return nmount(reinterpret_cast<struct iovec *>(entries),
                static_cast<unsigned int>(entry_count), mount_flags) == 0;
}

int change_permissions_recursive(const char *path) {
  if (!path || !*path) {
    return -1;
  }

  struct stat info;
  if (lstat(path, &info) != 0) {
    return -1;
  }
  if (S_ISLNK(info.st_mode)) {
    return 0;
  }
  if (!S_ISREG(info.st_mode) && !S_ISDIR(info.st_mode)) {
    return 0;
  }
  if (!S_ISDIR(info.st_mode)) {
    return chmod(path, 0777) == 0 ? 0 : -1;
  }

  DIR *dir = opendir(path);
  if (!dir) {
    return -1;
  }

  const size_t path_length = std::strlen(path);
  int result = 0;
  for (;;) {
    errno = 0;
    const struct dirent *entry = readdir(dir);
    if (!entry) {
      if (errno != 0) {
        result = -1;
      }
      break;
    }
    if (std::strcmp(entry->d_name, ".") == 0 ||
        std::strcmp(entry->d_name, "..") == 0) {
      continue;
    }

    const size_t name_length = std::strlen(entry->d_name);
    if (path_length + name_length + 2 > PATH_MAX) {
      result = -1;
      continue;
    }

    char child_path[PATH_MAX];
    const int written = std::snprintf(child_path, sizeof(child_path), "%s/%s",
                                      path, entry->d_name);
    if (written < 0 || static_cast<size_t>(written) >= sizeof(child_path)) {
      result = -1;
      continue;
    }

    if (change_permissions_recursive(child_path) != 0) {
      result = -1;
    }
  }
  closedir(dir);

  if (chmod(path, 0777) != 0) {
    return -1;
  }
  return result;
}

bool test_sb_file(const char *filename) {
  constexpr size_t kReadSize = 0x1024;
  if (!filename) {
    return false;
  }

  const int fd = open(filename, O_RDONLY);
  if (fd < 0) {
    return false;
  }

  struct stat info;
  if (fstat(fd, &info) < 0) {
    close(fd);
    return false;
  }

  const off_t file_size = info.st_size;
  char buffer[kReadSize];
  const auto readable_at = [&](off_t position) {
    return lseek(fd, position, SEEK_SET) >= 0 &&
           read(fd, buffer, kReadSize) >= 0;
  };

  const off_t middle_position =
      file_size / 2 > static_cast<off_t>(kReadSize)
          ? file_size / 2 - static_cast<off_t>(kReadSize / 2)
          : 0;
  const off_t end_position =
      file_size > static_cast<off_t>(kReadSize)
          ? file_size - static_cast<off_t>(kReadSize)
          : 0;
  const bool readable = read(fd, buffer, kReadSize) >= 0 &&
                        readable_at(middle_position) &&
                        readable_at(end_position);
  close(fd);
  return readable;
}

int daemon_last_ipc_error() {
  return g_last_ipc_error.load(std::memory_order_relaxed);
}

void reply(int sender_socket, bool error, std::string out_var) {
  g_last_ipc_error.store(error ? -1 : 0, std::memory_order_relaxed);
  aniketos::ipc_reply(sender_socket, BREW_RETURN_VALUE, error, out_var);
}

int get_shellui_pid() {
  return static_cast<int>(aniketos_find_pid("SceShellUI"));
}

int get_game_pid() {
  return static_cast<int>(aniketos_find_pid_ex("", false, true));
}

void ForceKillProc(int pid) {
  if (pid <= 1 || pid == getpid()) {
    return;
  }

  constexpr uintptr_t kDecidAuthId = 0x4800000000000022;
  const uintptr_t saved_authid = set_proc_authid(getpid(), kDecidAuthId);

  int result = 0;
  if (sceKernelTerminateProcess(pid, &result) != 0) {
    (void)kill(pid, SIGKILL);
  }
  set_proc_authid(getpid(), saved_authid);
}

static void shutdown_owned_process(pid_t pid) {
  if (pid <= 1 || pid == getpid()) {
    return;
  }
  if (kill(pid, SIGKILL) != 0 && errno != ESRCH) {
    ForceKillProc(static_cast<int>(pid));
  }
  usleep(200 * 1000);
}

static void stop_bt_audio_in_util(pid_t util_pid) {
  if (util_pid <= 1 || util_pid == getpid()) {
    return;
  }
  static std::atomic<bool> answered{false};
  pthread_t asker{};
  if (pthread_create(
          &asker, nullptr,
          [](void *) -> void * {
            IPC_Client &util = IPC_Client::getInstance(true);
            util.set_recv_timeout_ms(bt_audio_status::kUnloadWaitMs + 400);
            std::string response;
            (void)util.BtAudioCommand("stop", "", response);
            answered.store(true, std::memory_order_release);
            return nullptr;
          },
          nullptr) != 0) {
    return;
  }
  pthread_detach(asker);

  int waited_ms = 0;
  while (waited_ms < bt_audio_status::kUnloadWaitMs + 500 &&
         !answered.load(std::memory_order_acquire)) {
    usleep(50 * 1000);
    waited_ms += 50;
  }
}

void cmd_restart_shellui(void) {
  const int shellui_pid = get_shellui_pid();
  if (shellui_pid <= 0 || shellui_pid == getpid()) {
    return;
  }
  (void)unlink(ANIKETOS_DIST_JS_PENDING_PATH);
  (void)unlink(ANIKETOS_DIST_JS_UNCONFIRMED_PATH);
  ForceKillProc(shellui_pid);
  if (aniketos_proc_is_alive(shellui_pid)) {
    (void)kill(shellui_pid, SIGKILL);
    usleep(200 * 1000);
  }
}

[[noreturn]] void cmd_shutdown_aniketos_stack(void) {
  g_stack_shutting_down.store(true, std::memory_order_release);
  (void)aniketos_boot_guard_mark_ended(ANIKETOS_BOOT_STATE_PATH);
  is_handler_enabled = false;
  aniketos::daemon::backend::stop_pkg_server();
  aniketos::daemon::plugins::stop();
  aniketos::daemon::app_lifecycle::stop();
  app_lifecycle_listener_stop();
  aniketos::daemon::sprx_plugins::stop();
  aniketos::daemon::plugin_ipc::stop();
  app_jailbreak_set_enabled(false);
  shutdown_services();
  (void)unmount_sandboxes();
  usleep(100 * 1000);

  const pid_t util_pid = runtime_owned_util_pid();
  stop_bt_audio_in_util(util_pid);
  shutdown_owned_process(util_pid);
  aniketos_ready_clear(ANIKETOS_READY_UTIL);

  shutdown_owned_process(runtime_owned_private_loader_pid());
  (void)unlink(ANIKETOS_SYSTEM_TMP_ELFLDR_STATE);
  (void)unlink(ANIKETOS_SYSTEM_TMP_ELFLDR_BUSY);

  cmd_restart_shellui();

  aniketos_notify(true, "notify.stack.shutdown");
  usleep(200 * 1000);
  std::exit(0);
}
