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

#include "daemon_mounts.hpp"

#include "aniketos_backend/aniketos_backend_compat.hpp"
#include "daemon_ops.hpp"
#include "daemon_power_state.hpp"
#include "daemon_services.hpp"
#include "freebsd-helper.h"
#include "globalconf.hpp"
#include <aniketos/settings.hpp>
#include <aniketos/system_tmp.h>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <map>
#include <mutex>
#include <string>
#include <sys/_iovec.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <sys/sysctl.h>
#include <unistd.h>
#include <vector>

namespace {

using aniketos::daemon::backend::base_name;
using aniketos::daemon::backend::list_dir;
using aniketos::daemon::backend::path_exists;
using aniketos::daemon::backend::uptime_ms;
using aniketos::daemon::backend::write_asset;

constexpr const char *kSandboxRoot = "/mnt/sandbox/";
constexpr const char *kSandboxSystemTmp = "system_tmp/";
constexpr const char *kUserDataPath = "/user/data";
constexpr const char *kShellUiTitleId = "NPXS40087";
constexpr const char *kOwnedMountsFile =
    ANIKETOS_SYSTEM_TMP_ROOT "/sandbox_mounts.txt";
constexpr const char *kDriveSubdir = "mnt/";
constexpr int64_t kSandboxSettleSeconds = 10;
constexpr uint64_t kReapGraceMs = 45000;
constexpr int kReapForceAttempt = 15;
constexpr int kReapMaxAttempts = 30;
constexpr size_t kMinSandboxNameLength = 11;
constexpr int kZombieProcessState = 5;

bool directory_has_entries(const char *path) {
  std::vector<std::string> names;
  return list_dir(path, names) && !names.empty();
}

std::string strip_trailing_slashes(std::string path) {
  while (path.size() > 1 && path.back() == '/')
    path.pop_back();
  return path;
}

std::string sandbox_name(const std::string &path) {
  return base_name(strip_trailing_slashes(path));
}

std::string sandbox_title_id(const std::string &name) {
  const size_t separator = name.rfind('_');
  if (separator == std::string::npos || separator == 0)
    return {};
  return name.substr(0, separator);
}

bool path_within(const std::string &path, const std::string &root) {
  return path == root || path.starts_with(root + "/");
}

bool is_mounted_at(const std::string &path) {
  const std::string key = strip_trailing_slashes(path);
  struct statfs fs {};
  return statfs(key.c_str(), &fs) == 0 && key == fs.f_mntonname;
}

bool is_external_source(const std::string &path) {
  for (const char *source : external_mount_sources)
    if (path == source)
      return true;
  return false;
}

struct iovec make_mount_entry(const char *text) {
  return {const_cast<char *>(text), std::strlen(text) + 1};
}

bool mount_nullfs_at(const char *source, const char *target) {
  struct iovec args[] = {
      make_mount_entry("fstype"), make_mount_entry("nullfs"),
      make_mount_entry("from"),   make_mount_entry(source),
      make_mount_entry("fspath"), make_mount_entry(target),
  };
  const auto count =
      static_cast<unsigned int>(sizeof(args) / sizeof(args[0]));
  return nmount(args, count, 0) == 0;
}

std::mutex owned_mounts_mutex;
std::vector<std::string> owned_mounts;
bool owned_mounts_file_loaded = false;

void load_owned_mounts() {
  if (owned_mounts_file_loaded)
    return;
  owned_mounts_file_loaded = true;

  FILE *file = fopen(kOwnedMountsFile, "r");
  if (!file)
    return;

  char line[512];
  while (fgets(line, sizeof(line), file)) {
    std::string path = line;
    while (!path.empty() && (path.back() == '\n' || path.back() == '\r'))
      path.pop_back();
    if (path.starts_with(kSandboxRoot))
      owned_mounts.push_back(strip_trailing_slashes(path));
  }

  fclose(file);
}

void save_owned_mounts() {
  std::string text;
  for (const std::string &path : owned_mounts) {
    text += path;
    text.push_back('\n');
  }

  if (text.empty()) {
    unlink(kOwnedMountsFile);
    return;
  }

  (void)write_asset(kOwnedMountsFile,
                    reinterpret_cast<const uint8_t *>(text.data()),
                    text.size());
}

bool owns_mount(const std::string &target) {
  std::lock_guard<std::mutex> lock(owned_mounts_mutex);
  load_owned_mounts();
  const std::string key = strip_trailing_slashes(target);
  return std::find(owned_mounts.begin(), owned_mounts.end(), key) !=
         owned_mounts.end();
}

void set_mount_owned(const std::string &target, bool owned) {
  std::lock_guard<std::mutex> lock(owned_mounts_mutex);
  load_owned_mounts();

  const std::string key = strip_trailing_slashes(target);
  const auto entry = std::find(owned_mounts.begin(), owned_mounts.end(), key);
  const bool listed = entry != owned_mounts.end();
  if (owned == listed)
    return;

  if (owned)
    owned_mounts.push_back(key);
  else
    owned_mounts.erase(entry);

  save_owned_mounts();
}

std::string drive_target(const std::string &prefix,
                         const std::string &source) {
  return prefix + (is_external_source(source) ? kDriveSubdir : "") +
         base_name(source);
}

bool is_game_sandbox(const std::string &name) {
  return name.starts_with("CUSA") || name.starts_with("PPSA");
}

bool running_title_id(std::string &title_id) {
  int app_id = -1;
  return Get_Running_App_TID(title_id, app_id);
}

bool active_game_title_id(std::string &title_id) {
  return running_title_id(title_id) && title_id != kShellUiTitleId &&
         is_game_sandbox(title_id);
}

void forget_sandbox_state(const std::string &path) {
  std::lock_guard<std::mutex> lock(owned_mounts_mutex);
  load_owned_mounts();
  const bool erased =
      std::erase_if(owned_mounts, [&](const std::string &target) {
        return path_within(target, path);
      }) > 0;
  if (erased)
    save_owned_mounts();
}

std::mutex mount_mutex;

bool mount_drive_at(const char *source, const std::string &target) {
  std::lock_guard<std::mutex> lock(mount_mutex);
  if (directory_has_entries(target.c_str()) || is_mounted_at(target))
    return false;

  const bool created = mkdir(target.c_str(), 0777) == 0;
  if (mount_nullfs_at(source, target.c_str())) {
    set_mount_owned(target, true);
    return true;
  }

  if (created)
    rmdir(target.c_str());
  return false;
}

bool unmount_drive_at(const std::string &target) {
  std::lock_guard<std::mutex> lock(mount_mutex);
  if (!owns_mount(target))
    return false;

  bool released = unmount(target.c_str(), 0) == 0;
  bool detached = released || errno == EINVAL || errno == ENOENT;
  if (!detached) {
    released = unmount(target.c_str(), MNT_FORCE) == 0;
    detached = released;
  }

  if (detached)
    set_mount_owned(target, false);

  rmdir(target.c_str());
  return released;
}

bool is_sandbox_live(const std::string &sandbox) {
  return path_exists((sandbox + "app0").c_str());
}

bool is_sandbox_settled(const std::string &sandbox) {
  const std::string title_id = sandbox_title_id(sandbox_name(sandbox));
  if (title_id.empty())
    return false;

  std::string running_title;
  if (!running_title_id(running_title) || running_title != title_id)
    return false;

  const pid_t pid = static_cast<pid_t>(get_game_pid());
  if (pid <= 1)
    return false;

  alignas(kinfo_proc) uint8_t buffer[4096];
  size_t size = sizeof(buffer);
  int mib[] = {CTL_KERN, KERN_PROC, KERN_PROC_PID, static_cast<int>(pid)};
  if (sysctl(mib, 4, buffer, &size, nullptr, 0) != 0 ||
      size < sizeof(kinfo_proc))
    return false;

  const auto *process = reinterpret_cast<const kinfo_proc *>(buffer);
  if (process->ki_pid != pid || process->ki_stat == kZombieProcessState)
    return false;

  return std::time(nullptr) - process->ki_start.tv_sec >=
         kSandboxSettleSeconds;
}

std::vector<std::string> sandbox_directories(const std::string &title_id) {
  std::vector<std::string> names;
  list_dir(kSandboxRoot, names);

  const std::string prefix =
      title_id.empty() ? std::string() : title_id + "_";
  std::vector<std::string> directories;
  directories.reserve(names.size());

  for (const std::string &name : names)
    if (name.starts_with(prefix))
      directories.push_back(std::string(kSandboxRoot) + name + "/");

  std::sort(directories.begin(), directories.end());
  return directories;
}

std::string mount_into_sandbox(const std::string &title_id,
                               bool require_settled) {
  const std::vector<std::string> sandboxes = sandbox_directories(title_id);
  if (sandboxes.empty())
    return {};

  const std::string &live_sandbox = sandboxes.back();
  if (require_settled ? !is_sandbox_settled(live_sandbox)
                      : !is_sandbox_live(live_sandbox))
    return {};

  bool mounted = false;
  for (const char *source : external_mount_sources) {
    const std::string target = drive_target(live_sandbox, source);
    if (!directory_has_entries(source)) {
      if (owns_mount(target))
        mounted = true;
      continue;
    }

    if (directory_has_entries(target.c_str()) || is_mounted_at(target)) {
      mounted = true;
      continue;
    }

    mkdir((live_sandbox + kDriveSubdir).c_str(), 0777);
    if (!mount_drive_at(source, target))
      continue;
    mounted = true;
  }

  return mounted ? live_sandbox : std::string();
}

bool is_title_running(const std::string &title_id) {
  if (title_id.empty())
    return false;

  std::string running_title;
  return running_title_id(running_title) && running_title == title_id;
}

struct ReapState {
  std::map<std::string, int> attempts;
  std::map<std::string, uint64_t> dead_since;
  std::vector<std::string> abandoned;
};

ReapState &reap_state() {
  static ReapState state;
  return state;
}

int release_tree_locked(const std::string &path, bool force) {
  struct statfs *mounts = nullptr;
  const int count = getmntinfo(&mounts, MNT_NOWAIT);
  std::vector<std::string> targets;

  for (int i = 0; i < count; ++i) {
    const std::string target = mounts[i].f_mntonname;
    if (path_within(target, path))
      targets.push_back(target);
  }

  std::sort(targets.begin(), targets.end(),
            [](const std::string &lhs, const std::string &rhs) {
              return lhs.size() > rhs.size();
            });

  int released = 0;
  for (const std::string &target : targets) {
    bool unmounted = unmount(target.c_str(), force ? MNT_FORCE : 0) == 0;
    if (!unmounted && force && (errno == EINVAL || errno == EOPNOTSUPP))
      unmounted = unmount(target.c_str(), 0) == 0;
    if (!unmounted)
      continue;
    ++released;
    set_mount_owned(target, false);
  }

  return released;
}

bool remove_empty_tree(const std::string &path) {
  std::vector<std::string> names;
  if (list_dir(path, names)) {
    for (const std::string &name : names) {
      const std::string child = path + "/" + name;
      struct stat status {};
      if (lstat(child.c_str(), &status) == 0 && S_ISDIR(status.st_mode))
        remove_empty_tree(child);
    }
  }
  return rmdir(path.c_str()) == 0;
}

void apply_mount_setting(bool wanted, std::string &message) {
  if (!wanted) {
    const int released = unmount_drives();
    message = "Released " + std::to_string(released) + " drive(s)";
    return;
  }

  std::string title_id;
  if (!active_game_title_id(title_id)) {
    message = "Drives will mount when an app opens";
    return;
  }

  if (mount_drives_for_app(title_id).empty())
    message = "No drives to mount for " + title_id;
  else
    message = "Mounted drives for " + title_id;
}

}

int unmount_sandboxes() {
  int removed = unmount_drives();
  const std::string data_name = base_name(kUserDataPath);

  for (const std::string &sandbox : sandbox_directories("")) {
    if (unmount_drive_at(sandbox + data_name))
      ++removed;
    if (unmount_drive_at(sandbox + kSandboxSystemTmp + data_name))
      ++removed;
  }

  return removed;
}

int unmount_drives() {
  const std::vector<std::string> sandboxes = sandbox_directories("");
  int removed = 0;

  for (const char *source : external_mount_sources) {
    const std::string name = base_name(source);
    if (unmount_drive_at(std::string("/system_tmp/") + name))
      ++removed;
    for (const std::string &sandbox : sandboxes) {
      if (unmount_drive_at(drive_target(sandbox, source)))
        ++removed;
      if (unmount_drive_at(sandbox + kSandboxSystemTmp + name))
        ++removed;
    }
  }

  for (const std::string &sandbox : sandboxes)
    if (is_game_sandbox(sandbox_name(sandbox)))
      rmdir((sandbox + kDriveSubdir).c_str());

  return removed;
}

std::string mount_drives_for_app(const std::string &title_id) {
  return mount_into_sandbox(title_id, true);
}

std::string mount_drives_now(const std::string &title_id) {
  return mount_into_sandbox(title_id, false);
}

int mount_data_everywhere() {
  if (!directory_has_entries(kUserDataPath))
    return 0;

  const std::string data_name = base_name(kUserDataPath);
  int mounted = 0;

  for (const std::string &sandbox : sandbox_directories("")) {
    if (!is_game_sandbox(sandbox_name(sandbox)) || !is_sandbox_live(sandbox) ||
        !is_sandbox_settled(sandbox))
      continue;
    if (mount_drive_at(kUserDataPath, sandbox + data_name))
      ++mounted;
  }

  return mounted;
}

bool mount_data_now(const std::string &title_id) {
  if (!directory_has_entries(kUserDataPath))
    return false;

  const std::vector<std::string> sandboxes = sandbox_directories(title_id);
  if (sandboxes.empty() || !is_sandbox_live(sandboxes.back()))
    return false;

  const std::string target = sandboxes.back() + base_name(kUserDataPath);
  if (directory_has_entries(target.c_str()) || is_mounted_at(target))
    return true;
  return mount_drive_at(kUserDataPath, target);
}

int unmount_drives_in(const std::string &sandbox) {
  int removed = 0;
  for (const char *source : external_mount_sources)
    if (unmount_drive_at(drive_target(sandbox, source)))
      ++removed;
  if (unmount_drive_at(drive_target(sandbox, kUserDataPath)))
    ++removed;
  return removed;
}

int reap_sandboxes(const std::string &keep) {
  std::vector<std::string> names;
  if (!list_dir(kSandboxRoot, names))
    return 0;

  ReapState &state = reap_state();
  int released = 0;

  std::erase_if(state.attempts, [](const auto &entry) {
    return access(entry.first.c_str(), F_OK) != 0;
  });
  std::erase_if(state.dead_since, [](const auto &entry) {
    return access(entry.first.c_str(), F_OK) != 0;
  });

  for (auto it = state.abandoned.begin(); it != state.abandoned.end();) {
    if (access(it->c_str(), F_OK) == 0) {
      ++it;
      continue;
    }
    forget_sandbox_state(*it);
    it = state.abandoned.erase(it);
  }

  for (const std::string &name : names) {
    if (!is_game_sandbox(name) || name.size() < kMinSandboxNameLength)
      continue;

    const std::string path = std::string(kSandboxRoot) + name;
    if (!keep.empty() && path + "/" == keep)
      continue;
    if (std::find(state.abandoned.begin(), state.abandoned.end(), path) !=
        state.abandoned.end())
      continue;
    if (is_title_running(sandbox_title_id(name))) {
      state.dead_since.erase(path);
      continue;
    }

    const uint64_t now = static_cast<uint64_t>(uptime_ms());
    const auto dead_entry = state.dead_since.try_emplace(path, now).first;
    if (now - dead_entry->second < kReapGraceMs)
      continue;

    const int attempt = state.attempts[path];
    bool removed = false;
    {
      std::lock_guard<std::mutex> lock(mount_mutex);
      released += release_tree_locked(path, attempt >= kReapForceAttempt);
      if (remove_empty_tree(path)) {
        state.attempts.erase(path);
        state.dead_since.erase(path);
        forget_sandbox_state(path);
        removed = true;
      }
    }

    if (removed)
      continue;
    if (++state.attempts[path] >= kReapMaxAttempts) {
      state.attempts.erase(path);
      state.dead_since.erase(path);
      state.abandoned.push_back(path);
    }
  }

  return released;
}

bool set_mount_external(bool wanted, std::string &message) {
  if (!persist_settings(
          [wanted](aniketos::Settings &settings) {
            settings.mounts_external = wanted;
          },
          message))
    return false;

  apply_mount_setting(wanted, message);
  return true;
}

void *mounts_maintenance_thread(void *args) {
  (void)args;
  std::string mounted_sandbox;
  std::string mounted_title;
  bool unmounted_for_sleep = false;

  while (!g_stack_shutting_down.load(std::memory_order_acquire)) {
    if (daemon_power_state_is_sleeping()) {
      if (!unmounted_for_sleep) {
        (void)unmount_sandboxes();
        mounted_sandbox.clear();
        mounted_title.clear();
        unmounted_for_sleep = true;
      }
      sleep(1);
      continue;
    }

    unmounted_for_sleep = false;
    (void)mount_data_everywhere();

    std::string title_id;
    const bool have_app = active_game_title_id(title_id);
    const bool want_mounts = have_app && g_settings.snapshot().mounts_external;

    if (!mounted_sandbox.empty() &&
        (!want_mounts || title_id != mounted_title)) {
      (void)unmount_drives_in(mounted_sandbox);
      mounted_sandbox.clear();
      mounted_title.clear();
    }

    (void)reap_sandboxes(mounted_sandbox);

    if (want_mounts) {
      const std::string sandbox = mount_drives_for_app(title_id);
      if (!sandbox.empty()) {
        if (!mounted_sandbox.empty() && sandbox != mounted_sandbox)
          (void)unmount_drives_in(mounted_sandbox);
        mounted_sandbox = sandbox;
        mounted_title = title_id;
      }
    }

    sleep(1);
  }

  return nullptr;
}
