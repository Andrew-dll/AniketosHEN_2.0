/* Copyright (C) 2026 ItsJokerZz (nexHEN common/headers/sdk_defs.h subset)
 * Copyright (C) 2026 AniketosHEN
 *
 * GPL-3.0-or-later. PS5 AppInstUtil ABI structures used by the adapted
 * nexHEN package backend (pkg_install.cpp).
 */
#pragma once

#include <cstddef>
#include <cstdint>

#define SCE_APP_INSTALL_PLAYGO_SCENARIO_ID_SIZE 3
#define SCE_APP_INSTALL_CONTENT_ID_SIZE 0x30
#define SCE_APP_INSTALL_LANGUAGE_SIZE 8
#define SCE_APP_INSTALL_NUM_LANGUAGES 30
#define SCE_APP_INSTALL_NUM_IDS 64

typedef char SceAppInstallPlayGoScenarioId[SCE_APP_INSTALL_PLAYGO_SCENARIO_ID_SIZE];
typedef char SceAppInstallLanguage[SCE_APP_INSTALL_LANGUAGE_SIZE];
typedef char SceAppInstallContentId[SCE_APP_INSTALL_CONTENT_ID_SIZE];

struct SceAppInstallPkgInfo {
  SceAppInstallContentId content_id;
  int content_type;
  int content_platform;
};

struct SceAppInstallMetaInfo {
  const char *uri;
  const char *ex_uri;
  const char *playgo_scenario_id;
  const char *content_id;
  const char *content_name;
  const char *icon_url;
  uint32_t slot;
  uint32_t is_playgo;
  uint64_t pad[7];
};

struct SceAppInstallPlayGoInfo {
  SceAppInstallLanguage languages[SCE_APP_INSTALL_NUM_LANGUAGES];
  SceAppInstallPlayGoScenarioId playgo_scenario_ids[SCE_APP_INSTALL_NUM_IDS];
  SceAppInstallContentId content_ids[SCE_APP_INSTALL_NUM_IDS];
  unsigned char unknown[6480];
};

struct SceAppInstallErrorInfo {
  int32_t error_code;
  int32_t version;
  char description[512];
  char type[9];
};

struct SceAppInstallStatusInstalled {
  char status[16];
  char src_type[8];
  uint32_t remain_time;
  uint64_t downloaded_size;
  uint64_t initial_chunk_size;
  uint64_t total_size;
  uint32_t promote_progress;
  SceAppInstallErrorInfo error_info;
  int32_t local_copy_percent;
  bool is_copy_only;
};

static_assert(sizeof(SceAppInstallPkgInfo) == 56,
              "unexpected SceAppInstallPkgInfo size");
static_assert(offsetof(SceAppInstallMetaInfo, slot) == 0x30,
              "unexpected SceAppInstallMetaInfo layout");
static_assert(sizeof(SceAppInstallMetaInfo) == 0x70,
              "unexpected SceAppInstallMetaInfo size");
static_assert(sizeof(SceAppInstallPlayGoInfo) == 0x2700,
              "unexpected SceAppInstallPlayGoInfo size");
static_assert(sizeof(SceAppInstallErrorInfo) == 532,
              "unexpected SceAppInstallErrorInfo size");
static_assert(sizeof(SceAppInstallStatusInstalled) == 600,
              "unexpected SceAppInstallStatusInstalled size");
static_assert(offsetof(SceAppInstallStatusInstalled, error_info) == 60,
              "unexpected SceAppInstallStatusInstalled layout");
static_assert(offsetof(SceAppInstallStatusInstalled, local_copy_percent) == 592,
              "unexpected SceAppInstallStatusInstalled layout");
static_assert(offsetof(SceAppInstallStatusInstalled, is_copy_only) == 596,
              "unexpected SceAppInstallStatusInstalled layout");

extern "C" {
int sceAppInstUtilInitialize(void);
int sceAppInstUtilInstallByPackage(SceAppInstallMetaInfo *,
                                   SceAppInstallPkgInfo *,
                                   SceAppInstallPlayGoInfo *);
int sceAppInstUtilGetInstallStatus(const char *,
                                   SceAppInstallStatusInstalled *);
int sceAppInstUtilPauseInstall(const char *);
int sceAppInstUtilResumeInstall(const char *);
int sceAppInstUtilCancelInstall(const char *);

int sceKernelLoadStartModule(const char *name, size_t argc, const void *argv,
                             unsigned int flags, int option, int ret);
int sceKernelDlsym(int handle, const char *symbol, void **address);
}
