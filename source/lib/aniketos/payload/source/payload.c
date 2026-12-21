/* Copyright (C) 2025 OnionHEN / LightningMods */

#include <aniketos/payload.h>
#include <aniketos/elf_name.h>

#include <elfldr_remote.h>
#include <aniketos/notify.h>
#include <aniketos/proc_query.h>
#include <aniketos/system_tmp.h>

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static bool valid_payload_key(const char *key) {
  return key && key[0] && strcmp(key, ".") != 0 && strcmp(key, "..") != 0 &&
         strlen(key) < 64 && strchr(key, '/') == NULL &&
         strchr(key, '\\') == NULL;
}

bool aniketos_payload_is_elf(const void *buf, size_t size) {
  if (!buf || size < 4)
    return false;
  static const unsigned char kMagic[] = {0x7F, 'E', 'L', 'F'};
  return memcmp(buf, kMagic, sizeof(kMagic)) == 0;
}

bool aniketos_payload_elf_key_from_name(const char *name, char *out,
                                       size_t out_sz) {
  if (!name || !out || out_sz < 2)
    return false;

  const char *base = strrchr(name, '/');
  base = base ? base + 1 : name;
  if (!base[0] || strcmp(base, ".") == 0 || strcmp(base, "..") == 0)
    return false;

  size_t length = aniketos_elf_name_stem_n(base, strlen(base));
  if (length == 0)
    return false;
  if (length >= out_sz)
    length = out_sz - 1;

  memcpy(out, base, length);
  out[length] = '\0';
  return strcmp(out, ".") != 0 && strcmp(out, "..") != 0 &&
         strchr(out, '/') == NULL && strchr(out, '\\') == NULL;
}

void aniketos_payload_pid_path(char *out, size_t out_sz, const char *title_id) {
  aniketos_system_tmp_pid_path(out, out_sz, title_id);
}

pid_t aniketos_payload_read_pid_file(const char *pid_path) {
  if (!pid_path)
    return -1;
  const int fd = open(pid_path, O_RDONLY);
  if (fd < 0)
    return -1;
  char buf[32];
  const ssize_t len = read(fd, buf, sizeof(buf) - 1);
  close(fd);
  if (len <= 0)
    return -1;
  buf[len] = '\0';
  errno = 0;
  char *end = NULL;
  const long value = strtol(buf, &end, 10);
  if (errno != 0 || end == buf || *end != '\0' || value < 0 ||
      value > INT_MAX)
    return -1;
  return (pid_t)value;
}

void aniketos_payload_write_pid_file(const char *pid_path, pid_t pid) {
  if (!pid_path)
    return;
  if (pid <= 1) {
    unlink(pid_path);
    return;
  }

  mkdir(ANIKETOS_SYSTEM_TMP_ROOT, 0777);
  mkdir(ANIKETOS_SYSTEM_TMP_PID_ROOT, 0777);
  const int fd = open(pid_path, O_WRONLY | O_CREAT | O_TRUNC, 0666);
  if (fd < 0)
    return;
  char buf[32];
  const int len = snprintf(buf, sizeof(buf), "%d", pid);
  if (len > 0)
    (void)write(fd, buf, (size_t)len);
  close(fd);
}

bool aniketos_payload_running(const char *title_id) {
  if (!valid_payload_key(title_id))
    return false;
  char path[256];
  aniketos_payload_pid_path(path, sizeof(path), title_id);
  const pid_t pid = aniketos_payload_read_pid_file(path);
  if (pid <= 1 || !aniketos_proc_is_alive(pid)) {
    unlink(path);
    return false;
  }
  return true;
}

pid_t aniketos_payload_launch_elfldr(const char *title_id, const char *path) {
  if (!valid_payload_key(title_id) || !path || path[0] != '/')
    return -1;
  if (!elfldr_remote_aniketos_available())
    return -1;
  const pid_t pid = elfldr_remote_aniketos_launch_file_get_pid(path, NULL);
  return pid > 1 ? pid : -1;
}

uint8_t *aniketos_payload_read_file(const char *path, size_t *out_size) {
  if (!path || !out_size)
    return NULL;

  const int fd = open(path, O_RDONLY);
  if (fd < 0)
    return NULL;

  struct stat st;
  if (fstat(fd, &st) != 0 || st.st_size <= 0) {
    close(fd);
    return NULL;
  }

  const size_t expected = (size_t)st.st_size;
  uint8_t *buf = (uint8_t *)malloc(expected);
  if (!buf) {
    close(fd);
    return NULL;
  }

  size_t done = 0;
  while (done < expected) {
    const ssize_t got = read(fd, buf + done, expected - done);
    if (got < 0 && errno == EINTR)
      continue;
    if (got <= 0)
      break;
    done += (size_t)got;
  }
  close(fd);
  if (done != expected) {
    free(buf);
    return NULL;
  }
  *out_size = expected;
  return buf;
}

static bool read_head(const char *path, unsigned char *head, size_t size) {
  if (!path)
    return false;
  const int fd = open(path, O_RDONLY);
  if (fd < 0)
    return false;
  const ssize_t len = read(fd, head, size);
  close(fd);
  if (len <= 0)
    return false;
  if ((size_t)len < size)
    memset(head + len, 0, size - (size_t)len);
  return true;
}

bool aniketos_payload_load_with_key(const char *path, const char *filename,
                                    const char *requested_key) {
  unsigned char head[4];
  if (!read_head(path, head, sizeof(head)))
    return false;

  const char *base = filename;
  if (!base || !base[0]) {
    const char *slash = strrchr(path, '/');
    base = slash ? slash + 1 : path;
  }

  const size_t base_len = strlen(base);
  if (!aniketos_elf_name_has_suffix(base, base_len) ||
      aniketos_elf_name_stem_n(base, base_len) == 0) {
    aniketos_notify(1, "notify.payload.elf_only", base);
    return false;
  }

  if (!aniketos_payload_is_elf(head, sizeof(head))) {
    aniketos_notify(1, "notify.payload.invalid_elf", base);
    return false;
  }

  char key[64];
  if (requested_key && valid_payload_key(requested_key)) {
    snprintf(key, sizeof(key), "%s", requested_key);
  } else if (!aniketos_payload_elf_key_from_name(base, key, sizeof(key))) {
    aniketos_notify(1, "notify.payload.invalid_name", base);
    return false;
  }

  char pid_path[256];
  aniketos_payload_pid_path(pid_path, sizeof(pid_path), key);
  if (aniketos_payload_running(key))
    return true;

  const pid_t pid = aniketos_payload_launch_elfldr(key, path);
  aniketos_payload_write_pid_file(pid_path, pid);
  return pid > 1;
}

bool aniketos_payload_load(const char *path, const char *filename) {
  return aniketos_payload_load_with_key(path, filename, NULL);
}
