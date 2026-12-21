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

#include "aniketos_backend/aniketos_backend_compat.hpp"
#include "aniketos_backend/aniketos_package.hpp"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <dirent.h>
#include <fcntl.h>
#include <limits>
#include <map>
#include <mutex>
#include <pthread.h>
#include <string>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#include <utility>
#include <vector>

namespace aniketos::daemon::backend {

constexpr size_t kPackageLimit = 1024;
constexpr size_t kLooseFileLimit = 256;
constexpr size_t kPackageListLimit = 60000;
constexpr size_t kStorageEntryBudget = 400000;
constexpr int64_t kStorageRescanMs = 1000;
constexpr uint32_t kPackageMagic = 0x7f434e54;
constexpr uint32_t kPackageFihMagic = 0x7f464948;
constexpr uint32_t kPackageSfoEntry = 0x1000;
constexpr size_t kPackageEntrySize = 32;
constexpr size_t kPackageEntryLimit = 8192;
constexpr size_t kPackageSfoLimit = 4 * 1024 * 1024;
constexpr size_t kPackageFihHeaderSize = 0x70;
constexpr size_t kPackageFihBaseOffset = 0x58;
constexpr size_t kPackageReplyLimit = 60000;
constexpr size_t kPackageCacheLimit = 2048;

enum class StorageKind { Packages, Payloads, Plugins };

using StorageFiles = std::map<std::string, uint64_t>;

struct StorageCatalogue {
  StorageFiles packages, payloads, plugins;
};

static std::mutex storage_cache_mutex, storage_scan_mutex;
static StorageCatalogue storage_cache;
static std::atomic_bool storage_scan_done{false}, storage_scan_queued{false};

struct StorageWalk {
  StorageCatalogue &found;
  size_t budget;
  int64_t deadline;
  bool complete = true;
  bool cut_short = false;
};

std::string file_extension(const std::string &name) {
  const size_t dot = name.rfind('.');

  if (dot == std::string::npos)
    return "";

  std::string extension = name.substr(dot);

  for (char &c : extension)
    if (c >= 'A' && c <= 'Z')
      c += 'a' - 'A';

  return extension;
}

bool payload_extension(const std::string &extension) {
  return extension == ".elf" || extension == ".self";
}

static std::string trimmed_folder(std::string folder) {
  while (folder.size() > 1 && folder.back() == '/')
    folder.pop_back();

  return folder;
}

static std::vector<std::string> storage_mount_roots() {
  std::vector<std::string> roots;
  roots.reserve(16);

  for (const char *family : {"/mnt/usb", "/mnt/ext"})
    for (int index = 0; index < 8; index++)
      roots.push_back(family + std::to_string(index));

  return roots;
}

std::vector<std::string> storage_folders(const char *name) {
  const std::string folder_name = name;
  std::vector<std::string> folders{std::string(kDataRoot) + "/" + folder_name,
                                   "/data/" + folder_name};

  if (folder_name == "pkgs")
    folders.emplace_back("/data/pkg");

  for (const std::string &root : storage_mount_roots())
    folders.push_back(root + '/' + folder_name);

  return folders;
}

static std::vector<std::string> nested_storage_folders(const char *name) {
  std::vector<std::string> folders = storage_folders(name);
  std::vector<std::string> roots = {"/data"};

  for (const std::string &mount : storage_mount_roots())
    roots.push_back(mount);

  for (const std::string &root : roots) {
    DIR *dir = opendir(root.c_str());

    if (!dir)
      continue;

    while (dirent *entry = readdir(dir)) {
      if (entry->d_name[0] == '.' || entry->d_name[0] == '$' ||
          (entry->d_type != DT_DIR && entry->d_type != DT_UNKNOWN))
        continue;

      const std::string folder = root + '/' + entry->d_name + '/' + name;
      struct stat st {};

      if (std::find(folders.begin(), folders.end(), folder) == folders.end() &&
          !stat(folder.c_str(), &st) && S_ISDIR(st.st_mode))
        folders.push_back(folder);
    }

    closedir(dir);
  }

  return folders;
}

static void walk_storage(const std::string &folder, StorageKind kind,
                         StorageWalk &walk) {
  if (!walk.complete)
    return;

  DIR *dir = opendir(folder.c_str());

  if (!dir)
    return;

  while (walk.complete) {
    dirent *entry = readdir(dir);

    if (!entry)
      break;

    const char *name = entry->d_name;

    if (name[0] == '.' || name[0] == '$')
      continue;

    if (!walk.budget || (!(--walk.budget & 63) && walk.deadline &&
                         uptime_ms() >= walk.deadline)) {
      walk.complete = false;
      walk.cut_short = true;
      break;
    }

    const std::string path = folder + '/' + name;
    struct stat st {};
    unsigned char type = entry->d_type;

    if (type == DT_UNKNOWN) {
      if (lstat(path.c_str(), &st))
        continue;

      type = S_ISREG(st.st_mode) ? DT_REG : 0;
    }

    if (type != DT_REG)
      continue;

    const std::string extension = file_extension(name);
    StorageFiles *files = nullptr;
    size_t limit = kLooseFileLimit;

    switch (kind) {
    case StorageKind::Packages:
      if (extension == ".pkg") {
        files = &walk.found.packages;
        limit = kPackageLimit;
      }
      break;

    case StorageKind::Payloads:
      if (payload_extension(extension))
        files = &walk.found.payloads;
      break;

    case StorageKind::Plugins:
      if (extension == ".prx" || extension == ".sprx" ||
          extension == ".elf" || extension == ".self")
        files = &walk.found.plugins;
      break;
    }

    if (!files || files->size() >= limit)
      continue;

    if ((!st.st_mode && lstat(path.c_str(), &st)) || !S_ISREG(st.st_mode))
      continue;

    (*files)[path] = static_cast<uint64_t>(st.st_size);
  }

  closedir(dir);
}

static void drop_missing(StorageFiles &files) {
  for (auto entry = files.begin(); entry != files.end();) {
    struct stat st {};

    if (lstat(entry->first.c_str(), &st) || !S_ISREG(st.st_mode)) {
      entry = files.erase(entry);
    } else {
      entry->second = static_cast<uint64_t>(st.st_size);
      ++entry;
    }
  }
}

void rescan_storage(bool limited) {
  std::unique_lock<std::mutex> scan_lock(storage_scan_mutex, std::defer_lock);

  if (limited) {
    if (!scan_lock.try_lock())
      return;
  } else {
    scan_lock.lock();
  }

  StorageCatalogue found;

  {
    std::lock_guard<std::mutex> guard(storage_cache_mutex);

    found = storage_cache;
  }

  drop_missing(found.packages);
  drop_missing(found.payloads);
  drop_missing(found.plugins);

  StorageWalk walk{found, kStorageEntryBudget,
                   limited ? uptime_ms() + kStorageRescanMs : 0};

  for (const std::string &folder : storage_folders("pkgs"))
    walk_storage(folder, StorageKind::Packages, walk);

  for (const std::string &root : storage_mount_roots())
    walk_storage(root, StorageKind::Packages, walk);

  if (walk.complete) {
    for (const std::string &folder : nested_storage_folders("payloads"))
      walk_storage(folder, StorageKind::Payloads, walk);
  }

  if (walk.complete) {
    for (const std::string &folder : nested_storage_folders("plugins"))
      walk_storage(folder, StorageKind::Plugins, walk);
  }

  {
    std::lock_guard<std::mutex> guard(storage_cache_mutex);

    std::swap(storage_cache, found);
  }

  storage_scan_done = true;
  scan_lock.unlock();

  if (limited && walk.cut_short)
    start_storage_scan();
}

static void *storage_scan_thread(void *) {
  rescan_storage(false);
  storage_scan_queued = false;

  return nullptr;
}

void start_storage_scan() {
  if (storage_scan_queued.exchange(true))
    return;

  storage_scan_done = false;

  pthread_t thread;

  if (pthread_create(&thread, nullptr, storage_scan_thread, nullptr)) {
    storage_scan_queued = false;
    storage_scan_done = true;
    return;
  }

  pthread_detach(thread);
}

void await_storage_scan() {
  for (int attempt = 0; attempt < 60 && !storage_scan_done; attempt++)
    usleep(50000);
}

static std::vector<std::string>
found_files(StorageFiles StorageCatalogue::*collection) {
  std::lock_guard<std::mutex> guard(storage_cache_mutex);
  const StorageFiles &files = storage_cache.*collection;
  std::vector<std::string> paths;

  paths.reserve(files.size());

  for (const auto &entry : files)
    paths.push_back(entry.first);

  return paths;
}

std::vector<std::string> found_payloads() {
  return found_files(&StorageCatalogue::payloads);
}

std::vector<std::string> found_plugins() {
  return found_files(&StorageCatalogue::plugins);
}

std::string find_packages() {
  await_storage_scan();

  StorageCatalogue live;

  {
    std::lock_guard<std::mutex> guard(storage_cache_mutex);

    live.packages = storage_cache.packages;
  }

  StorageFiles &files = live.packages;
  const std::string own_folder = trimmed_folder(kPkgsDir);
  const std::string own_prefix = own_folder + '/';

  for (auto entry = files.lower_bound(own_prefix);
       entry != files.end() && entry->first.starts_with(own_prefix);)
    entry = files.erase(entry);

  StorageWalk walk{live, kStorageEntryBudget, 0};

  walk_storage(own_folder, StorageKind::Packages, walk);

  std::string result;

  for (const auto &[path, size] : files) {
    const std::string line = path + '\t' + std::to_string(size) + '\n';

    if (result.size() + line.size() > kPackageListLimit)
      break;

    result += line;
  }

  return result;
}

static std::mutex package_info_mutex;
static std::map<std::string, std::string> package_info_cache;

static uint32_t read_be32(const uint8_t *bytes) {
  return static_cast<uint32_t>(bytes[0]) << 24 |
         static_cast<uint32_t>(bytes[1]) << 16 |
         static_cast<uint32_t>(bytes[2]) << 8 |
         static_cast<uint32_t>(bytes[3]);
}

static uint64_t read_le64(const uint8_t *bytes) {
  uint64_t value = 0;

  for (int i = 7; i >= 0; --i)
    value = (value << 8) | bytes[i];

  return value;
}

static bool read_at(int fd, void *out, size_t size, uint64_t offset) {
  const uint64_t limit =
      static_cast<uint64_t>(std::numeric_limits<off_t>::max());

  if (offset > limit || static_cast<uint64_t>(size) > limit - offset)
    return false;

  uint8_t *bytes = static_cast<uint8_t *>(out);
  size_t done = 0;

  while (done < size) {
    const ssize_t count =
        pread(fd, bytes + done, size - done,
              static_cast<off_t>(offset + done));

    if (count < 0 && errno == EINTR)
      continue;

    if (count <= 0)
      return false;

    done += static_cast<size_t>(count);
  }

  return true;
}

static std::string package_sfo(int fd) {
  uint8_t header[0x20];

  if (!read_at(fd, header, sizeof(header), 0))
    return "";

  uint64_t base = 0;

  if (read_be32(header) == kPackageFihMagic) {
    uint8_t fih[kPackageFihHeaderSize];

    if (!read_at(fd, fih, sizeof(fih), 0))
      return "";

    base = read_le64(fih + kPackageFihBaseOffset);

    if (!read_at(fd, header, sizeof(header), base) ||
        read_be32(header) != kPackageMagic)
      return "";
  } else if (read_be32(header) != kPackageMagic) {
    return "";
  }

  const uint32_t count = read_be32(header + 0x10);
  const uint32_t table = read_be32(header + 0x18);

  if (!count || count > kPackageEntryLimit)
    return "";

  std::vector<uint8_t> entries(count * kPackageEntrySize);

  if (!read_at(fd, entries.data(), entries.size(), base + table))
    return "";

  for (uint32_t i = 0; i < count; i++) {
    const uint8_t *entry = entries.data() + i * kPackageEntrySize;

    if (read_be32(entry) != kPackageSfoEntry)
      continue;

    const uint32_t offset = read_be32(entry + 0x10);
    const uint32_t size = read_be32(entry + 0x14);

    if (!size || size > kPackageSfoLimit)
      return "";

    std::string sfo(size, '\0');

    return read_at(fd, sfo.data(), size, base + offset) ? sfo : "";
  }

  return "";
}

static std::string printable_text(std::string text) {
  for (char &c : text)
    if (static_cast<unsigned char>(c) < 0x20)
      c = ' ';

  while (!text.empty() && text.back() == ' ')
    text.pop_back();

  return text;
}

std::string read_package_sfo(const std::string &path) {
  const int fd = open(path.c_str(), O_RDONLY);

  if (fd < 0)
    return "";

  const std::string sfo = package_sfo(fd);

  close(fd);

  return sfo;
}

static std::string read_package_info(const std::string &path) {
  const std::string sfo = read_package_sfo(path);

  if (sfo.empty())
    return "\t\t";

  const std::string version =
      sfo_text(sfo, sfo_text(sfo, "CATEGORY") == "ac" ? "VERSION" : "APP_VER");

  return printable_text(sfo_text(sfo, "TITLE_ID")) + '\t' +
         printable_text(version) + '\t' +
         printable_text(sfo_text(sfo, "TITLE"));
}

static std::string cached_package_info(const std::string &line) {
  std::lock_guard<std::mutex> guard(package_info_mutex);
  const auto cached = package_info_cache.find(line);

  if (cached != package_info_cache.end())
    return cached->second;

  if (package_info_cache.size() >= kPackageCacheLimit)
    package_info_cache.clear();

  const std::string path = line.substr(0, line.find('\t'));
  std::string info = read_package_info(path);

  package_info_cache[line] = info;

  return info;
}

std::string describe_packages(const std::string &list) {
  std::string described;

  for (size_t start = 0; start < list.size();) {
    size_t end = list.find('\n', start);

    if (end == std::string::npos)
      end = list.size();

    const std::string line = list.substr(start, end - start);

    start = end + 1;

    if (line.empty())
      continue;

    described += line + '\t' + cached_package_info(line) + '\n';
  }

  return described.size() <= kPackageReplyLimit ? described : list;
}

}
