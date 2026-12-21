/* Copyright (C) 2026 OnionHEN / LightningMods */

#include <aniketos/distribution.h>
#include "payload_autostart.h"

#include "bootstrap_notify.h"
#include "bootstrap_safety.h"
#include "kstuff_probe.h"

#include <elfldr_remote.h>
#include <aniketos/payload.h>
#include <aniketos/payload_config.h>
#include <aniketos/platform.h>
#include <aniketos/update_files.h>

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

typedef struct PayloadEntry {
  char *path;
  char *filename;
  AniketosPayloadConfig config;
} PayloadEntry;

typedef struct PayloadList {
  PayloadEntry *entries;
  size_t count;
} PayloadList;

static const char *const kPayloadDirectories[] = {
    "/mnt/usb0/" ANIKETOS_DIST_DIR_NAME "/payloads",
    "/mnt/usb1/" ANIKETOS_DIST_DIR_NAME "/payloads",
    "/mnt/usb2/" ANIKETOS_DIST_DIR_NAME "/payloads",
    "/mnt/usb3/" ANIKETOS_DIST_DIR_NAME "/payloads",
    "/mnt/usb0/onionhen/payloads",
    "/mnt/usb0/" ANIKETOS_DIST_LEGACY_DIR_NAME "/payloads",
    "/mnt/usb1/onionhen/payloads",
    "/mnt/usb1/" ANIKETOS_DIST_LEGACY_DIR_NAME "/payloads",
    "/mnt/usb2/onionhen/payloads",
    "/mnt/usb2/" ANIKETOS_DIST_LEGACY_DIR_NAME "/payloads",
    "/mnt/usb3/onionhen/payloads",
    "/mnt/usb3/" ANIKETOS_DIST_LEGACY_DIR_NAME "/payloads",
    ANIKETOS_DIST_USER_DATA_ROOT "/payloads",
    ANIKETOS_DIST_DATA_ROOT "/payloads",
};

static void payload_list_destroy(PayloadList *list) {
  for (size_t i = 0; i < list->count; ++i) {
    free(list->entries[i].path);
    free(list->entries[i].filename);
  }
  free(list->entries);
}

static bool payload_list_contains_path(const PayloadList *list,
                                       const char *path) {
  for (size_t i = 0; i < list->count; ++i) {
    if (strcmp(list->entries[i].path, path) == 0)
      return true;
  }
  return false;
}

static bool payload_list_append(PayloadList *list, const char *path,
                                const char *filename) {
  char *path_copy = strdup(path);
  char *filename_copy = strdup(filename);
  if (!path_copy || !filename_copy) {
    free(path_copy);
    free(filename_copy);
    return false;
  }

  PayloadEntry *entries = (PayloadEntry *)realloc(
      list->entries, (list->count + 1) * sizeof(*list->entries));
  if (!entries) {
    free(path_copy);
    free(filename_copy);
    return false;
  }

  list->entries = entries;
  PayloadEntry *entry = &list->entries[list->count];
  entry->path = path_copy;
  entry->filename = filename_copy;
  (void)aniketos_payload_config_load(path, &entry->config);
  ++list->count;
  return true;
}

static bool is_elf_filename(const char *filename) {
  const char *extension = strrchr(filename, '.');
  return extension && extension != filename && strcmp(extension, ".elf") == 0;
}

static bool is_internal_staging_name(const char *filename) {
  const size_t length = strlen(filename);
  if (length != ANIKETOS_PAYLOAD_IDENTITY_SIZE - 1 + 4 || filename[0] != 'p')
    return false;
  for (size_t i = 1; i < ANIKETOS_PAYLOAD_IDENTITY_SIZE - 1; ++i) {
    const char c = filename[i];
    if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f')))
      return false;
  }
  return true;
}

static void scan_payload_directory(PayloadList *list, const char *directory,
                                   DIR *dir) {
  struct dirent *entry;
  while ((entry = readdir(dir)) != NULL) {
    if (!is_elf_filename(entry->d_name))
      continue;

    char path[512];
    const int path_len = snprintf(path, sizeof(path), "%s/%s", directory,
                                  entry->d_name);
    char marker_path[512];
    const int marker_len = snprintf(marker_path, sizeof(marker_path),
                                    "%s/%s.auto_start", directory,
                                    entry->d_name);
    if (path_len <= 0 || (size_t)path_len >= sizeof(path) || marker_len <= 0 ||
        (size_t)marker_len >= sizeof(marker_path))
      continue;
    if (!if_exists(marker_path))
      continue;

    const int fd = open(path, O_RDONLY | O_NONBLOCK);
    if (fd < 0)
      continue;
    struct stat st;
    const bool regular = fstat(fd, &st) == 0 && S_ISREG(st.st_mode);
    close(fd);
    if (!regular)
      continue;

    char canonical[ANIKETOS_PAYLOAD_PATH_SIZE];
    if (!aniketos_payload_canonical_path(path, canonical, sizeof(canonical)))
      continue;
    if (strncmp(canonical, ANIKETOS_DIST_DATA_ROOT "/payloads/",
                sizeof(ANIKETOS_DIST_DATA_ROOT "/payloads/") - 1) == 0 &&
        is_internal_staging_name(entry->d_name))
      continue;
    if (payload_list_contains_path(list, canonical))
      continue;
    if (!payload_list_append(list, canonical, entry->d_name))
      break;
  }
}

static bool is_hen_copy(const char *path) {
  static const char kTag[] = ANIKETOS_HEN_VERSION_TAG_PREFIX;
  enum { kTagLength = sizeof(kTag) - 1, kChunk = 64 * 1024 };
  const int fd = open(path, O_RDONLY);
  if (fd < 0)
    return false;
  char *buffer = malloc(kChunk + kTagLength);
  if (!buffer) {
    close(fd);
    return false;
  }

  size_t kept = 0;
  bool found = false;
  while (!found) {
    const ssize_t n = read(fd, buffer + kept, kChunk);
    if (n < 0 && errno == EINTR)
      continue;
    if (n <= 0)
      break;
    const size_t length = kept + (size_t)n;
    for (size_t i = 0; i + kTagLength <= length && !found; ++i) {
      found =
          buffer[i] == kTag[0] && memcmp(buffer + i, kTag, kTagLength) == 0;
    }
    kept = length < kTagLength - 1 ? length : kTagLength - 1;
    memmove(buffer, buffer + length - kept, kept);
  }
  free(buffer);
  close(fd);
  return found;
}

static int compare_payload_entries(const void *a, const void *b) {
  const PayloadEntry *left = (const PayloadEntry *)a;
  const PayloadEntry *right = (const PayloadEntry *)b;
  return aniketos_payload_compare(left->config.priority, left->path,
                                  right->config.priority, right->path);
}

static PayloadList find_autostart_payloads(void) {
  PayloadList list = {0};
  enum {
    kDirectoryCount =
        sizeof(kPayloadDirectories) / sizeof(kPayloadDirectories[0])
  };
  struct stat seen[kDirectoryCount];
  size_t seen_count = 0;
  for (size_t i = 0; i < kDirectoryCount; ++i) {
    DIR *dir = opendir(kPayloadDirectories[i]);
    if (!dir)
      continue;

    struct stat st;
    const bool have_stat = fstat(dirfd(dir), &st) == 0;
    bool scanned = false;
    if (have_stat) {
      for (size_t j = 0; j < seen_count; ++j) {
        if (seen[j].st_dev == st.st_dev && seen[j].st_ino == st.st_ino) {
          scanned = true;
          break;
        }
      }
    }
    if (!scanned) {
      if (have_stat)
        seen[seen_count++] = st;
      scan_payload_directory(&list, kPayloadDirectories[i], dir);
    }
    closedir(dir);
  }
  if (list.count > 1)
    qsort(list.entries, list.count, sizeof(*list.entries),
          compare_payload_entries);
  return list;
}

void bootstrap_payload_autostart(bool enabled) {
  if (!enabled)
    return;
  if (!elfldr_remote_aniketos_available()) {
    bootstrap_notify("notify.payload.autostart_skipped");
    return;
  }

  PayloadList list = find_autostart_payloads();
  for (size_t i = 0; i < list.count; ++i) {
    const PayloadEntry *entry = &list.entries[i];
    if (strcasestr(entry->filename, "elfldr") != NULL)
      continue;
    if (is_hen_copy(entry->path))
      continue;

    bool duplicate_name = false;
    for (size_t j = 0; j < i && !duplicate_name; ++j)
      duplicate_name =
          strcasecmp(list.entries[j].filename, entry->filename) == 0;
    if (duplicate_name)
      continue;

    if (strncasecmp(entry->filename, "kstuff", 6) == 0 &&
        kstuff_already_running())
      continue;

    char identity[ANIKETOS_PAYLOAD_IDENTITY_SIZE];
    if (!aniketos_payload_identity_from_path(entry->path, identity,
                                             sizeof(identity)))
      continue;
    if (aniketos_payload_running(identity))
      continue;

    unsigned int remaining = (unsigned int)entry->config.delay_seconds;
    while (remaining)
      remaining = sleep(remaining);
    bootstrap_step("autostart %s", entry->filename);
    if (!aniketos_payload_load_with_key(entry->path, entry->filename,
                                        identity)) {
      bootstrap_notify("notify.payload.load_failed_path", entry->path);
    }
  }

  payload_list_destroy(&list);
}
