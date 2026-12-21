/* Copyright (C) 2026 OnionHEN / LightningMods */

#include <aniketos/distribution.h>
#include "bootstrap_assets.h"

#include <aniketos/fs.h>
#include <aniketos/notify.h>

#include <stdint.h>
#include <stdio.h>
#include <sys/stat.h>

extern uint8_t sicon_start[];
extern const unsigned int sicon_size;
extern uint8_t websrv_elf_start[];
extern const unsigned int websrv_elf_size;
extern uint8_t shsrv_elf_start[];
extern const unsigned int shsrv_elf_size;
extern uint8_t gdbsrv_elf_start[];
extern const unsigned int gdbsrv_elf_size;
extern uint8_t rpcsrv_elf_start[];
extern const unsigned int rpcsrv_elf_size;
extern uint8_t ftpsrv_elf_start[];
extern const unsigned int ftpsrv_elf_size;
extern uint8_t klogsrv_elf_start[];
extern const unsigned int klogsrv_elf_size;

#define ANIKETOS_ICON(name)                                                    \
  extern uint8_t name##_start[];                                               \
  extern const unsigned int name##_size;
#include "icon_manifest.inc"
#undef ANIKETOS_ICON

typedef struct EmbeddedAsset {
  const char *name;
  const uint8_t *data;
  const unsigned int *size;
} EmbeddedAsset;

static const EmbeddedAsset kEmbeddedAssets[] = {
#define ANIKETOS_ICON(name) {#name ".png", name##_start, &name##_size},
#include "icon_manifest.inc"
#undef ANIKETOS_ICON
    {"websrv.elf", websrv_elf_start, &websrv_elf_size},
    {"shsrv.elf", shsrv_elf_start, &shsrv_elf_size},
    {"gdbsrv.elf", gdbsrv_elf_start, &gdbsrv_elf_size},
    {"rpcsrv.elf", rpcsrv_elf_start, &rpcsrv_elf_size},
    {"ftpsrv.elf", ftpsrv_elf_start, &ftpsrv_elf_size},
    {"klogsrv.elf", klogsrv_elf_start, &klogsrv_elf_size},
};

static void write_asset(const EmbeddedAsset *asset) {
  char path[256];
  const int length =
      snprintf(path, sizeof(path), ANIKETOS_DIST_DATA_ROOT "/assets/%s",
               asset->name);
  if (length < 0 || (size_t)length >= sizeof(path))
    return;
  (void)write_file_atomic_if_changed(path, asset->data, *asset->size);
}

bool bootstrap_assets_write_notify_icon(void) {
  (void)mkdir("/user/data", 0777);
  (void)mkdir(ANIKETOS_DIST_USER_DATA_ROOT, 0777);
  if (bootstrap_logo_recoloured() && if_exists(ANIKETOS_NOTIFY_ICON_PATH))
    return true;
  return write_file_atomic_if_changed(ANIKETOS_NOTIFY_ICON_PATH, sicon_start,
                                      sicon_size);
}

bool bootstrap_assets_write(void) {
  (void)mkdir(ANIKETOS_DIST_DATA_ROOT, 0777);
  (void)mkdir(ANIKETOS_DIST_DATA_ROOT "/assets", 0777);
  const bool icon_ready = bootstrap_assets_write_notify_icon();

  for (size_t i = 0;
       i < sizeof(kEmbeddedAssets) / sizeof(kEmbeddedAssets[0]); ++i)
    write_asset(&kEmbeddedAssets[i]);

  (void)mkdir("/system_ex/vsh_asset", 0777);
  (void)write_file_atomic_if_changed("/system_ex/vsh_asset/onionhen.png",
                                     sicon_start, sicon_size);
  return icon_ready;
}
