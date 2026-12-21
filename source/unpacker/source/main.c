/* Copyright (C) 2025 OnionHEN / LightningMods */

#include <aniketos/boot_safety.h>
#include <aniketos/conflict.h>
#include <aniketos/distribution.h>
#include <aniketos/notify.h>
#include <elfldr_remote.h>

#include <stdint.h>
#include <stdlib.h>

#include "bootstrap_cache.h"
#include "bootstrap_payload.h"
#include "update_chain_run.h"

int32_t sceKernelSendNotificationRequest(int32_t device, void *req, size_t size,
                                         int32_t blocking);

static void cache_bootstrap_elf(const uint8_t *elf, size_t elf_size,
                                size_t expected_size) {
  if (elf_size == expected_size)
    (void)bootstrap_cache_commit(ANIKETOSHEN_CACHED_ELF, elf, elf_size);
}

int main(void) {
  aniketos_notify_set_send(sceKernelSendNotificationRequest);

  const char *conflict = aniketos_conflict_detect();
  if (conflict) {
    aniketos_notify(0, "notify.boot.conflict", conflict);
    return 0;
  }

  if (aniketos_instance_lock_busy(ANIKETOS_BOOT_LOCK_PATH))
    return 0;

  if (update_chain_run())
    return 0;

  uint8_t expected_sha1[SHA1_DIGEST_SIZE];
  const bool have_sha1 = bootstrap_payload_expected_sha1(expected_sha1);
  const size_t expected_size = bootstrap_payload_expected_size();

  (void)bootstrap_cache_prepare_dir();
  if (have_sha1) {
    uint8_t *cached = bootstrap_cache_load(ANIKETOSHEN_CACHED_ELF,
                                           expected_size, expected_sha1,
                                           SHA1_DIGEST_SIZE);
    if (cached) {
      const bool sent = elfldr_remote_send_bytes_to(ELFLDR_REMOTE_PORT, cached,
                                                    expected_size);
      free(cached);
      if (sent)
        return 0;
    }
  }

  uint8_t *elf = NULL;
  size_t elf_size = 0;
  switch (bootstrap_payload_decompress(&elf, &elf_size)) {
  case BOOTSTRAP_PAYLOAD_OK:
    break;
  case BOOTSTRAP_PAYLOAD_NOMEM:
    aniketos_notify(0,
                    "Failed to allocate memory for decompressed " ANIKETOS_DIST_NAME
                    " payload!");
    return -1;
  case BOOTSTRAP_PAYLOAD_LZMA:
    aniketos_notify(0, "Failed to decompress " ANIKETOS_DIST_NAME " payload!");
    return -1;
  case BOOTSTRAP_PAYLOAD_INVALID:
  default:
    return 0;
  }

  if (!elfldr_remote_send_bytes_to(ELFLDR_REMOTE_PORT, elf, elf_size)) {
    aniketos_notify(0, "notify.elfldr.need_9021");
    free(elf);
    return -1;
  }

  if (have_sha1)
    cache_bootstrap_elf(elf, elf_size, expected_size);

  free(elf);
  return 0;
}
