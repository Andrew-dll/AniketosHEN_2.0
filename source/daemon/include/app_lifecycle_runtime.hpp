/* Copyright (C) 2026 OnionHEN / LightningMods */

#pragma once

#include <cstdint>
#include <string_view>
#include <sys/types.h>

namespace aniketos::daemon::app_lifecycle {

bool start();
void stop();

bool publish_big_app_started(pid_t pid, uint32_t app_id,
                             std::string_view title_id);
bool publish_big_app_exited(pid_t pid, uint32_t app_id,
                            std::string_view title_id);

}
