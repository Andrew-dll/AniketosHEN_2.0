/* Copyright (C) 2025 OnionHEN / LightningMods */

#include "shellui_payload_state.hpp"

#include "external_symbols.hpp"

#include <aniketos/proc_query.h>
#include <aniketos/system_tmp.h>

#include <cerrno>
#include <cstdlib>
#include <fcntl.h>
#include <limits>
#include <unistd.h>

static pid_t shellui_payload_drop_stale_pid(const char *pid_path) {
  if (pid_path && pid_path[0])
    unlink(pid_path);
  return -1;
}

void shellui_payload_pid_path(char *out, size_t out_sz, const char *key) {
  (void)aniketos_system_tmp_pid_path(out, out_sz, key);
}

pid_t shellui_payload_read_pid_file(const char *pid_path) {
  if (!pid_path || !pid_path[0])
    return -1;
  const int fd = open(pid_path, O_RDONLY);
  if (fd < 0)
    return -1;
  char buffer[32];
  const int bytes = static_cast<int>(read(fd, buffer, sizeof(buffer) - 1));
  close(fd);
  if (bytes <= 0)
    return -1;
  buffer[bytes] = '\0';
  errno = 0;
  char *end = nullptr;
  const long value = std::strtol(buffer, &end, 10);
  if (errno != 0 || end == buffer || *end != '\0' || value < 0 ||
      value > std::numeric_limits<pid_t>::max())
    return -1;
  return static_cast<pid_t>(value);
}

pid_t shellui_payload_validate_pid(pid_t pid, const char *pid_path,
                                   const char *) {
  if (pid <= 1)
    return shellui_payload_drop_stale_pid(pid_path);

  if (!aniketos_proc_is_alive(pid))
    return shellui_payload_drop_stale_pid(pid_path);

  char process_name[32] = {};
  if (sceKernelGetProcessName &&
      sceKernelGetProcessName(static_cast<int>(pid), process_name) < 0) {
    return shellui_payload_drop_stale_pid(pid_path);
  }

  return pid;
}

pid_t shellui_payload_resolve_recorded_pid(const char *key, char *pid_path,
                                           size_t pid_path_sz) {
  char local_pid_path[256];
  char *path = pid_path;
  size_t path_sz = pid_path_sz;

  if (!path || path_sz == 0) {
    path = local_pid_path;
    path_sz = sizeof(local_pid_path);
  }

  shellui_payload_pid_path(path, path_sz, key);
  return shellui_payload_validate_pid(shellui_payload_read_pid_file(path), path,
                                      key);
}
