/* Copyright (C) 2026 OnionHEN / LightningMods */

#include <aniketos/distribution.h>
#include "bootstrap_filesystem.h"

#include "bootstrap_notify.h"
#include <stddef.h>
#include <sys/_iovec.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <unistd.h>

#define BUILD_IOVEC(value)                                                     \
  { .iov_base = (void *)(value), .iov_len = __builtin_strlen(value) + 1 }

static bool remount(const char *device, const char *path) {
  struct iovec iov[] = {
      BUILD_IOVEC("fstype"),   BUILD_IOVEC("exfatfs"),
      BUILD_IOVEC("fspath"),   BUILD_IOVEC(path),
      BUILD_IOVEC("from"),     BUILD_IOVEC(device),
      BUILD_IOVEC("large"),    BUILD_IOVEC("yes"),
      BUILD_IOVEC("timezone"), BUILD_IOVEC("static"),
      BUILD_IOVEC("async"),    {NULL, 0},
      BUILD_IOVEC("ignoreacl"), {NULL, 0},
  };
  return nmount(iov, sizeof(iov) / sizeof(iov[0]), MNT_UPDATE) == 0;
}

void bootstrap_filesystem_create_directories(void) {
  mkdir(ANIKETOS_DIST_DATA_ROOT, 0777);
  mkdir(ANIKETOS_DIST_DATA_ROOT "/payloads", 0777);
  mkdir(ANIKETOS_DIST_DATA_ROOT "/plugins", 0777);
  mkdir(ANIKETOS_DIST_DATA_ROOT "/assets", 0777);
  mkdir(ANIKETOS_DIST_DATA_ROOT "/games", 0777);
}

bool bootstrap_filesystem_mount_system(void) {
  if (!remount("/dev/ssd0.system_ex", "/system_ex")) {
    bootstrap_notify("notify.mount.system_ex");
    return false;
  }
  if (!remount("/dev/ssd0.system", "/system")) {
    bootstrap_notify("notify.mount.system");
    return false;
  }
  return true;
}

void bootstrap_filesystem_disable_updates(void) {
  (void)unlink("/update/PS5UPDATE.PUP");
  (void)unlink("/update/PS5UPDATE.PUP.net.temp");
  (void)unmount("/update", MNT_FORCE);
}
