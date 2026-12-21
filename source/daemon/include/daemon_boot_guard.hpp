#pragma once

#include "daemon_power_state.hpp"

void boot_guard_note_power_state(DaemonPowerState state);
void boot_guard_mark_running_later();
