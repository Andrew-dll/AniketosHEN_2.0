/* Copyright (C) 2025 OnionHEN / LightningMods */

#include <aniketos/notify.h>

#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

#include <dirent.h>
#include <sys/stat.h>

namespace {

bool is_dot_entry(const char *name) {
  return std::strcmp(name, ".") == 0 || std::strcmp(name, "..") == 0;
}

std::string join_path(const char *directory, const char *name) {
  return std::string(directory) + '/' + name;
}

}

uint64_t calculateTotalSize(const char *path) {
  DIR *directory = opendir(path);
  if (directory == nullptr) {
    aniketos_notify(false, "notify.fs.size_failed", path);
    return 0;
  }

  uint64_t total = 0;
  for (;;) {
    errno = 0;
    struct dirent *entry = readdir(directory);
    if (entry == nullptr) {
      if (errno != 0) {
        closedir(directory);
        aniketos_notify(false, "notify.fs.size_failed", path);
        return 0;
      }
      break;
    }
    if (is_dot_entry(entry->d_name))
      continue;

    const std::string entry_path = join_path(path, entry->d_name);
    struct stat entry_status {};
    if (lstat(entry_path.c_str(), &entry_status) != 0)
      continue;

    if (S_ISDIR(entry_status.st_mode))
      total += calculateTotalSize(entry_path.c_str());
    else if (S_ISREG(entry_status.st_mode))
      total += static_cast<uint64_t>(entry_status.st_size);
  }

  closedir(directory);
  return total;
}

bool copyFile(const char *source, const char *destination) {
  FILE *source_file = fopen(source, "rb");
  if (source_file == nullptr) {
    aniketos_notify(false, "notify.fs.copy_file", source);
    return false;
  }

  FILE *destination_file = fopen(destination, "wb");
  if (destination_file == nullptr) {
    aniketos_notify(false, "notify.fs.copy_file", destination);
    fclose(source_file);
    return false;
  }

  char buffer[4096];
  const char *failed_path = nullptr;
  for (;;) {
    const size_t bytes_read = fread(buffer, 1, sizeof(buffer), source_file);
    if (bytes_read == 0) {
      if (ferror(source_file))
        failed_path = source;
      break;
    }
    if (fwrite(buffer, 1, bytes_read, destination_file) != bytes_read) {
      failed_path = destination;
      break;
    }
  }

  if (fclose(destination_file) != 0 && failed_path == nullptr)
    failed_path = destination;
  fclose(source_file);

  if (failed_path != nullptr) {
    aniketos_notify(false, "notify.fs.copy_file", failed_path);
    return false;
  }
  return true;
}

bool copyRecursive(const char *source, const char *destination) {
  DIR *source_directory = opendir(source);
  if (source_directory == nullptr) {
    aniketos_notify(false, "notify.fs.copy_recursive", source);
    return false;
  }

  struct stat destination_status {};
  if (lstat(destination, &destination_status) != 0) {
    if (mkdir(destination, 0777) != 0) {
      aniketos_notify(false, "notify.fs.copy_recursive", destination);
      closedir(source_directory);
      return false;
    }
  } else if (!S_ISDIR(destination_status.st_mode)) {
    aniketos_notify(false, "notify.fs.copy_recursive", destination);
    closedir(source_directory);
    return false;
  }

  for (;;) {
    errno = 0;
    struct dirent *entry = readdir(source_directory);
    if (entry == nullptr) {
      if (errno != 0) {
        aniketos_notify(false, "notify.fs.copy_recursive", source);
        closedir(source_directory);
        return false;
      }
      break;
    }
    if (is_dot_entry(entry->d_name))
      continue;

    const std::string source_path = join_path(source, entry->d_name);
    const std::string destination_path =
        join_path(destination, entry->d_name);

    struct stat source_status {};
    if (lstat(source_path.c_str(), &source_status) != 0) {
      aniketos_notify(false, "notify.fs.copy_recursive",
                      source_path.c_str());
      closedir(source_directory);
      return false;
    }

    if (S_ISDIR(source_status.st_mode)) {
      if (!copyRecursive(source_path.c_str(), destination_path.c_str())) {
        closedir(source_directory);
        return false;
      }
    } else if (S_ISREG(source_status.st_mode)) {
      if (!copyFile(source_path.c_str(), destination_path.c_str())) {
        aniketos_notify(false, "notify.fs.copy_recursive",
                        source_path.c_str());
        closedir(source_directory);
        return false;
      }
    }
  }

  closedir(source_directory);
  return true;
}
