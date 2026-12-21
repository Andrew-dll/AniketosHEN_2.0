/* Copyright (C) 2026 OnionHEN / LightningMods */

#include "update_chain_run.h"

#include "update_chain.h"

#include <elfldr_remote.h>
#include <aniketos/boot_safety.h>
#include <aniketos/fs.h>
#include <aniketos/notify.h>
#include <aniketos/update_key.h>
#include <aniketos/version.h>

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

__attribute__((used)) static const char kVersionTag[] =
    ANIKETOS_HEN_VERSION_TAG_PREFIX ANIKETOSHEN_VERSION ";";

static uint8_t *read_file(const char *path, size_t limit, size_t *size) {
  struct stat st;
  const int fd = open(path, O_RDONLY);
  if (fd < 0)
    return NULL;
  uint8_t *data = NULL;
  size_t used = 0;
  if (fstat(fd, &st) == 0 && S_ISREG(st.st_mode) && st.st_size >= 0 &&
      (unsigned long long)st.st_size <= limit)
    data = malloc((size_t)st.st_size + 1);
  const size_t expected = data ? (size_t)st.st_size : 0;
  while (data && used < expected) {
    const ssize_t n = read(fd, data + used, expected - used);
    if (n < 0 && errno == EINTR)
      continue;
    if (n <= 0)
      break;
    used += (size_t)n;
  }
  close(fd);
  if (!data || used != expected) {
    free(data);
    return NULL;
  }
  data[used] = '\0';
  *size = used;
  return data;
}

static bool skip_requested(void) {
  char path[64];
  if (if_exists(ANIKETOS_DIST_DATA_ROOT "/" ANIKETOS_UPDATE_SKIP_NAME))
    return true;
  for (int usb = 0; usb < 8; ++usb) {
    snprintf(path, sizeof(path), "/mnt/usb%d/" ANIKETOS_DIST_DIR_NAME "/%s",
             usb, ANIKETOS_UPDATE_SKIP_NAME);
    if (if_exists(path))
      return true;
  }
  return false;
}

static bool write_attempt(const UpdateAttempt *attempt) {
  char text[160];
  return update_chain_format_attempt(attempt, text, sizeof(text)) &&
         write_file_atomic(ANIKETOS_UPDATE_ATTEMPT_PATH, text, strlen(text));
}

static void set_aside(void) {
  if (rename(ANIKETOS_UPDATE_READY_PATH, ANIKETOS_UPDATE_REJECTED_PATH) == 0)
    unlink(ANIKETOS_UPDATE_ATTEMPT_PATH);
}

bool update_chain_run(void) {
  size_t size = 0;
  char *text = (char *)read_file(ANIKETOS_UPDATE_READY_PATH, 64 * 1024, &size);
  UpdateReady ready;
  const bool have_ready = text && update_chain_parse_ready(text, &ready);
  free(text);
  if (!have_ready || !update_chain_wanted(ANIKETOSHEN_VERSION, &ready))
    return false;

  UpdateAttempt attempt;
  text = (char *)read_file(ANIKETOS_UPDATE_ATTEMPT_PATH, 1024, &size);
  const bool have_attempt = text && update_chain_parse_attempt(text, &attempt);
  free(text);

  uint8_t pubkey[32];
  const bool have_key =
      aniketos_update_parse_pubkey(ANIKETOS_UPDATE_PUBKEY_HEX, pubkey);
  const bool skip = skip_requested();
  size_t elf_size = 0;
  uint8_t *elf =
      skip ? NULL
           : read_file(ANIKETOS_UPDATE_ELF_PATH, ANIKETOS_UPDATE_MAX_BYTES,
                       &elf_size);
  const UpdateChainInput input = {
      .own_version = ANIKETOSHEN_VERSION,
      .ready = &ready,
      .elf = elf,
      .elf_size = elf_size,
      .pubkey = have_key ? pubkey : NULL,
      .skip = skip,
      .attempt = have_attempt ? &attempt : NULL,
      .previous_cut_short = aniketos_boot_guard_previous_cut_short(
          ANIKETOS_BOOT_STATE_PATH, ANIKETOS_BOOT_SESSION_PATH),
  };
  UpdateAttempt next;
  const UpdateChainAction action = update_chain_decide(&input, &next, NULL);

  bool handed_over = false;
  switch (action) {
  case UPDATE_CHAIN_SEND:
    if (!write_attempt(&next))
      break;
    handed_over = elfldr_remote_send_bytes_to(ELFLDR_REMOTE_PORT, elf, elf_size);
    if (!handed_over) {
      if (next.count > 0)
        --next.count;
      next.sent = false;
      (void)write_attempt(&next);
    }
    break;
  case UPDATE_CHAIN_PAUSE:
    (void)write_attempt(&next);
    aniketos_notify(0, "notify.update.retry_next", ready.version,
                    ANIKETOSHEN_VERSION);
    break;
  case UPDATE_CHAIN_REJECT:
    set_aside();
    aniketos_notify(0, "notify.update.rejected", ready.version,
                    ANIKETOSHEN_VERSION);
    break;
  case UPDATE_CHAIN_INVALID:
    set_aside();
    aniketos_notify(0, "notify.update.invalid", ready.version,
                    ANIKETOSHEN_VERSION);
    break;
  case UPDATE_CHAIN_NONE:
    break;
  }
  free(elf);
  return handed_over;
}
