/* Copyright (C) 2025 OnionHEN / LightningMods */
#pragma once

#include <cstdint>

enum class DaemonPowerState : uint8_t {
  Unknown,
  Working,
  MainOnStandby,
  SuspendOnGoing,
};

DaemonPowerState daemon_power_state_get();
void daemon_power_state_wait_change(unsigned int timeout_us);
bool daemon_power_state_is_sleeping(DaemonPowerState state);
bool daemon_power_state_is_sleeping();
