/* Copyright (C) 2025 OnionHEN / LightningMods

This program is free software; you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by the
Free Software Foundation; either version 3, or (at your option) any
later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program; see the file COPYING. If not, see
<http://www.gnu.org/licenses/>.  */

#pragma once

#include <cstdint>
#include <string>

namespace np_signin {

// Writes the offline NP auth/config files and per-user sign-in registry
// state for the activated account. Reboot is required to apply the state.
bool Apply(int32_t user_id, const std::string& username,
           uint64_t account_id, uint32_t account_number);

bool IsPresent(int32_t user_id);

}  // namespace np_signin
