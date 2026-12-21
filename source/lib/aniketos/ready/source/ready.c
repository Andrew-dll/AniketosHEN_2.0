/* Copyright (C) 2025 OnionHEN / LightningMods */

#include <aniketos/ready.h>

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static bool valid_name(const char *name) {
  if (!name || !*name)
    return false;
  for (const char *p = name; *p; ++p) {
    if (*p == '/' || *p == '.' || *p == '\\')
      return false;
  }
  return true;
}

static bool parse_pid(const char *text, pid_t *pid_out) {
  if (*text < '0' || *text > '9')
    return false;
  int value = 0;
  for (const char *p = text; *p; ++p) {
    if (*p < '0' || *p > '9')
      return false;
    const int digit = *p - '0';
    if (value > (INT_MAX - digit) / 10)
      return false;
    value = value * 10 + digit;
  }
  if (value <= 0)
    return false;
  *pid_out = (pid_t)value;
  return true;
}

bool aniketos_ready_path(const char *name, char *buf, size_t buflen) {
  if (!valid_name(name) || !buf || buflen < 32)
    return false;
  const int n = snprintf(buf, buflen, "%s/%s", ANIKETOS_READY_ROOT, name);
  return n > 0 && (size_t)n < buflen;
}

static void ensure_root(void) {
  mkdir(ANIKETOS_SYSTEM_TMP_ROOT, 0777);
  mkdir(ANIKETOS_READY_ROOT, 0777);
}

static bool write_all(int fd, const char *data, size_t len) {
  while (len > 0) {
    const ssize_t written = write(fd, data, len);
    if (written < 0 && errno == EINTR)
      continue;
    if (written <= 0)
      return false;
    data += written;
    len -= (size_t)written;
  }
  return true;
}

static bool write_path(const char *path, const char *value) {
  const int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0666);
  if (fd < 0)
    return false;
  const bool ok = write_all(fd, value, strlen(value));
  close(fd);
  return ok;
}

static bool touch_path(const char *path) {
  return write_path(path, "1");
}

static bool path_exists(const char *path) {
  struct stat st;
  return stat(path, &st) == 0;
}

bool aniketos_ready_signal(const char *name) {
  char path[256];
  if (!aniketos_ready_path(name, path, sizeof(path)))
    return false;
  ensure_root();
  return touch_path(path);
}

bool aniketos_ready_signal_pid(const char *name, pid_t pid) {
  char path[256];
  char value[32];
  if (pid <= 0 || !aniketos_ready_path(name, path, sizeof(path)))
    return false;
  const int n = snprintf(value, sizeof(value), "%ld", (long)pid);
  if (n <= 0 || (size_t)n >= sizeof(value))
    return false;
  ensure_root();
  return write_path(path, value);
}

bool aniketos_ready_clear(const char *name) {
  char path[256];
  if (!aniketos_ready_path(name, path, sizeof(path)))
    return false;
  return unlink(path) == 0 || errno == ENOENT;
}

int aniketos_ready_clear_stale_claims(pid_t keep) {
  static const char kPrefix[] = "toolbox_claim_";
  DIR *dir = opendir(ANIKETOS_READY_ROOT);
  if (!dir)
    return 0;
  int cleared = 0;
  struct dirent *entry;
  while ((entry = readdir(dir)) != NULL) {
    if (strncmp(entry->d_name, kPrefix, sizeof(kPrefix) - 1) != 0)
      continue;
    pid_t pid;
    if (!parse_pid(entry->d_name + sizeof(kPrefix) - 1, &pid))
      continue;
    if (keep > 0 && pid == keep)
      continue;
    char path[256];
    if (aniketos_ready_path(entry->d_name, path, sizeof(path)) &&
        unlink(path) == 0)
      ++cleared;
  }
  closedir(dir);
  return cleared;
}

bool aniketos_ready_claim(const char *name) {
  char path[256];
  if (!aniketos_ready_path(name, path, sizeof(path))) {
    errno = EINVAL;
    return false;
  }
  ensure_root();
  const int fd = open(path, O_WRONLY | O_CREAT | O_EXCL, 0666);
  if (fd < 0)
    return false;
  (void)write(fd, "1", 1);
  close(fd);
  return true;
}

bool aniketos_ready_is_set(const char *name) {
  char path[256];
  if (!aniketos_ready_path(name, path, sizeof(path)))
    return false;
  return path_exists(path);
}

static bool read_pid_path(const char *path, pid_t *pid_out) {
  char value[32];
  const int fd = open(path, O_RDONLY);
  if (fd < 0)
    return false;
  const ssize_t n = read(fd, value, sizeof(value));
  close(fd);
  if (n <= 0 || n >= (ssize_t)sizeof(value))
    return false;
  value[n] = '\0';
  return parse_pid(value, pid_out);
}

bool aniketos_ready_read_pid(const char *name, pid_t *pid_out) {
  char path[256];
  if (!pid_out || !aniketos_ready_path(name, path, sizeof(path)))
    return false;
  return read_pid_path(path, pid_out);
}

bool aniketos_ready_matches_pid(const char *name, pid_t pid) {
  pid_t published = 0;
  return pid > 0 && aniketos_ready_read_pid(name, &published) &&
         published == pid;
}

static bool wait_until_ready(const char *name, pid_t pid, int timeout_ms,
                             int poll_ms) {
  if (timeout_ms < 0)
    timeout_ms = 0;
  const long long minimum_poll_ms = 1;
  if (poll_ms < minimum_poll_ms)
    poll_ms = minimum_poll_ms;
  long long waited = 0;
  for (;;) {
    if (pid > 0 ? aniketos_ready_matches_pid(name, pid)
                : aniketos_ready_is_set(name))
      return true;
    if (waited >= timeout_ms)
      return false;
    const long long remaining = timeout_ms - waited;
    const int step = remaining < poll_ms ? (int)remaining : poll_ms;
    if (step <= 0)
      return false;
    usleep((useconds_t)step * 1000u);
    waited += step;
  }
}

bool aniketos_ready_wait(const char *name, int timeout_ms, int poll_ms) {
  if (!valid_name(name))
    return false;
  return wait_until_ready(name, 0, timeout_ms, poll_ms);
}

bool aniketos_ready_wait_pid(const char *name, pid_t pid, int timeout_ms,
                             int poll_ms) {
  if (!valid_name(name) || pid <= 0)
    return false;
  return wait_until_ready(name, pid, timeout_ms, poll_ms);
}
