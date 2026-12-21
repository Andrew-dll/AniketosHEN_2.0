/* Copyright (C) 2026 OnionHEN / LightningMods */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct BootstrapLaunchPlan {
  bool kstuff_autoload;
  bool kstuff_user_override;
  bool launch_daemon;
} BootstrapLaunchPlan;

bool bootstrap_stack_running(void);

int bootstrap_launch_services(uint32_t firmware_version,
                              const BootstrapLaunchPlan *plan);

#ifdef __cplusplus
}
#endif
