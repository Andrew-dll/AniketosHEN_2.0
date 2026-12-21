/* Copyright (C) 2025 OnionHEN / LightningMods */

#include <aniketos/fs.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static bool is_directory_entry(const char *path, unsigned char type) {
  if (type == DT_DIR) {
    return true;
  }
  if (type != DT_UNKNOWN) {
    return false;
  }
  struct stat st;
  if (lstat(path, &st) != 0) {
    return false;
  }
  return S_ISDIR(st.st_mode);
}

bool if_exists(const char *path) {
  if (path == NULL) {
    return false;
  }
  struct stat st;
  return stat(path, &st) == 0;
}

bool touch_file(const char *path) {
  if (path == NULL) {
    return false;
  }
  const int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0777);
  if (fd < 0) {
    return false;
  }
  close(fd);
  return true;
}

bool write_file_atomic(const char *path, const void *data, size_t size) {
  if (path == NULL || path[0] == '\0' || (size > 0 && data == NULL)) {
    return false;
  }

  char temp_path[1024];
  const int length =
      snprintf(temp_path, sizeof(temp_path), "%s.tmp.%d", path, (int)getpid());
  if (length < 0 || (size_t)length >= sizeof(temp_path)) {
    return false;
  }

  unlink(temp_path);
  const int fd = open(temp_path, O_WRONLY | O_CREAT | O_TRUNC, 0777);
  if (fd < 0) {
    return false;
  }

  const uint8_t *cursor = (const uint8_t *)data;
  size_t remaining = size;
  while (remaining > 0) {
    const ssize_t written = write(fd, cursor, remaining);
    if (written < 0 && errno == EINTR) {
      continue;
    }
    if (written <= 0) {
      close(fd);
      unlink(temp_path);
      return false;
    }
    cursor += (size_t)written;
    remaining -= (size_t)written;
  }

  if (fsync(fd) != 0) {
    close(fd);
    unlink(temp_path);
    return false;
  }
  if (close(fd) != 0) {
    unlink(temp_path);
    return false;
  }
  if (rename(temp_path, path) != 0) {
    unlink(temp_path);
    return false;
  }
  return true;
}

static bool ensure_directory(const char *path) {
  if (mkdir(path, 0777) == 0) {
    return true;
  }
  if (errno != EEXIST) {
    return false;
  }
  struct stat st;
  return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

bool mkdir_tree(const char *path) {
  if (path == NULL || path[0] == '\0') {
    return false;
  }

  char current[1024];
  const size_t length = strlen(path);
  if (length >= sizeof(current)) {
    return false;
  }
  memcpy(current, path, length + 1);

  for (size_t i = 1; i < length; ++i) {
    if (current[i] != '/') {
      continue;
    }
    current[i] = '\0';
    if (!ensure_directory(current)) {
      return false;
    }
    current[i] = '/';
  }
  return ensure_directory(current);
}

static bool join_path(char *buffer, size_t size, const char *parent,
                      const char *name) {
  const int written = snprintf(buffer, size, "%s/%s", parent, name);
  return written >= 0 && (size_t)written < size;
}

static size_t count_tree_entries(const char *path) {
  DIR *dir = opendir(path);
  size_t count = 1;
  if (dir == NULL) {
    return count;
  }

  struct dirent *entry;
  while ((entry = readdir(dir)) != NULL) {
    if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) {
      continue;
    }
    char child[1024];
    if (!join_path(child, sizeof(child), path, entry->d_name)) {
      ++count;
      continue;
    }
    count += is_directory_entry(child, entry->d_type)
                 ? count_tree_entries(child)
                 : 1;
  }
  closedir(dir);
  return count;
}

static void advance_progress(aniketos_fs_progress_fn progress, void *user,
                             size_t *completed, size_t total) {
  if (completed == NULL) {
    return;
  }
  ++(*completed);
  if (progress != NULL) {
    progress(*completed, total, user);
  }
}

static bool rmtree_impl(const char *path, aniketos_fs_progress_fn progress,
                        void *user, size_t *completed, size_t total) {
  DIR *dir = opendir(path);
  if (dir == NULL) {
    return false;
  }

  bool removed_all = true;
  struct dirent *entry;
  while ((entry = readdir(dir)) != NULL) {
    if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) {
      continue;
    }

    char child[1024];
    if (!join_path(child, sizeof(child), path, entry->d_name)) {
      removed_all = false;
      continue;
    }

    if (is_directory_entry(child, entry->d_type)) {
      if (!rmtree_impl(child, progress, user, completed, total)) {
        removed_all = false;
      }
    } else if (unlink(child) == 0) {
      advance_progress(progress, user, completed, total);
    } else {
      removed_all = false;
    }
  }

  if (closedir(dir) != 0) {
    removed_all = false;
  }
  if (rmdir(path) == 0) {
    advance_progress(progress, user, completed, total);
  } else {
    removed_all = false;
  }
  return removed_all;
}

bool rmtree(const char *path) {
  if (path == NULL) {
    return false;
  }
  return rmtree_impl(path, NULL, NULL, NULL, 0);
}

bool rmtree_with_progress(const char *path, aniketos_fs_progress_fn progress,
                          void *user) {
  if (path == NULL) {
    return false;
  }
  const size_t total = count_tree_entries(path);
  if (progress != NULL) {
    progress(0, total, user);
  }
  size_t completed = 0;
  return rmtree_impl(path, progress, user, &completed, total);
}
