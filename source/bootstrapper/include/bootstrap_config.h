/* Copyright (C) 2026 OnionHEN / LightningMods */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct BootstrapConfig {
  uint32_t firmware_version;
  char firmware_text[32];
  bool kstuff_autoload;
  bool payload_autostart_enabled;
} BootstrapConfig;

bool bootstrap_config_load(BootstrapConfig *config);

int32_t bootstrap_foreground_user(void);

#ifdef __cplusplus
}
#endif
