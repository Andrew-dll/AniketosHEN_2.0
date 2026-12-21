#include "plugin_manager_runtime.hpp"
#include "plugin_directory_watcher.hpp"

#include <aniketos/plugin_manager.hpp>
#include <aniketos/proc_query.h>
#include <aniketos/system_tmp.h>
#include <elfldr_remote.h>

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <fcntl.h>
#include <limits>
#include <signal.h>
#include <string>
#include <sys/stat.h>
#include <unistd.h>

namespace aniketos::daemon::plugins {
namespace {

constexpr int kStopPollAttempts = 10;
constexpr unsigned kStopPollIntervalUs = 50 * 1000;

std::string pid_file_key(std::string_view plugin_id) {
  return "plugin_" + std::string(plugin_id);
}

std::string pid_file_path(std::string_view plugin_id) {
  const std::string key = pid_file_key(plugin_id);
  char path[256]{};
  if (!aniketos_system_tmp_pid_path(path, sizeof(path), key.c_str())) return {};
  return path;
}

class DaemonRuntime final : public plugin::ProcessRuntime {
public:
  pid_t recover(std::string_view plugin_id) override {
    const std::string path = pid_file_path(plugin_id);
    if (path.empty()) return -1;
    int fd = -1;
    do {
      fd = open(path.c_str(), O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
    } while (fd < 0 && errno == EINTR);
    if (fd < 0) return -1;
    char value[32]{};
    size_t total = 0;
    bool read_ok = true;
    while (total < sizeof(value) - 1) {
      const ssize_t count =
          read(fd, value + total, sizeof(value) - 1 - total);
      if (count < 0) {
        if (errno == EINTR) continue;
        read_ok = false;
        break;
      }
      if (count == 0) break;
      total += static_cast<size_t>(count);
    }
    close(fd);
    if (!read_ok || total == 0 || total >= sizeof(value) - 1) return -1;
    char *end = nullptr;
    errno = 0;
    const long parsed = std::strtol(value, &end, 10);
    const bool newline_terminated =
        end == value + total - 1 && *end == '\n';
    if (errno != 0 || end == value || parsed <= 1 ||
        parsed > std::numeric_limits<pid_t>::max() ||
        parsed == static_cast<long>(getpid()) ||
        (end != value + total && !newline_terminated)) {
      return -1;
    }
    return static_cast<pid_t>(parsed);
  }

  pid_t launch(const plugin::PluginFile &plugin_file) override {
    if (!elfldr_remote_aniketos_available()) return -1;
    return elfldr_remote_aniketos_launch_file_get_pid(plugin_file.path.c_str(),
                                                       nullptr);
  }

  bool alive(pid_t pid) override { return aniketos_proc_is_alive(pid); }

  void persist(std::string_view plugin_id, pid_t pid) override {
    const std::string path = pid_file_path(plugin_id);
    if (path.empty()) return;
    if (pid <= 1) {
      (void)unlink(path.c_str());
      return;
    }
    (void)mkdir(ANIKETOS_SYSTEM_TMP_ROOT, 0777);
    (void)mkdir(ANIKETOS_SYSTEM_TMP_PID_ROOT, 0777);
    int fd = -1;
    do {
      fd = open(path.c_str(),
                O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW | O_CLOEXEC, 0666);
    } while (fd < 0 && errno == EINTR);
    if (fd < 0) {
      (void)unlink(path.c_str());
      return;
    }
    char value[32]{};
    const int length = std::snprintf(value, sizeof(value), "%d\n", pid);
    bool complete = length > 0 && static_cast<size_t>(length) < sizeof(value);
    if (complete) {
      const size_t target = static_cast<size_t>(length);
      size_t offset = 0;
      while (offset < target) {
        const ssize_t written = write(fd, value + offset, target - offset);
        if (written < 0) {
          if (errno == EINTR) continue;
          complete = false;
          break;
        }
        if (written == 0) {
          complete = false;
          break;
        }
        offset += static_cast<size_t>(written);
      }
    }
    if (close(fd) != 0) complete = false;
    if (!complete) (void)unlink(path.c_str());
  }

  void stop(pid_t pid, uint32_t flags) override {
    if (pid <= 1 || pid == getpid()) return;
    if (flags & plugin::kFlagStopSupported) {
      (void)kill(pid, SIGTERM);
      for (int attempt = 0;
           attempt < kStopPollAttempts && aniketos_proc_is_alive(pid);
           ++attempt)
        usleep(kStopPollIntervalUs);
    }
    if (aniketos_proc_is_alive(pid)) (void)kill(pid, SIGKILL);
  }
};

plugin::Manager &manager() {
  static DaemonRuntime runtime;
  static plugin::Manager instance(plugin::Repository{}, runtime);
  return instance;
}

void handle_watcher_event(void *) { reconcile(); }

PluginDirectoryWatcher &watcher() {
  static PluginDirectoryWatcher instance(plugin::kInstallRoot,
                                         handle_watcher_event, nullptr);
  return instance;
}

}

void start() {
  (void)manager().reconcile(true);
  (void)watcher().start();
}

void reconcile() { (void)manager().reconcile(); }

void stop() {
  watcher().stop();
  manager().stop_all();
}

std::vector<plugin::InventoryEntry> inventory() {
  return manager().inventory();
}

plugin::OperationResult start_plugin(std::string_view plugin_id) {
  return manager().start(plugin_id);
}

plugin::OperationResult stop_plugin(std::string_view plugin_id) {
  return manager().stop(plugin_id);
}

plugin::OperationResult reload_plugin(std::string_view plugin_id) {
  return manager().reload(plugin_id);
}

plugin::OperationResult remove_plugin(std::string_view plugin_id) {
  return manager().remove(plugin_id);
}

plugin::OperationResult set_auto_start(std::string_view plugin_id, bool enabled) {
  return manager().set_auto_start(plugin_id, enabled);
}

}
