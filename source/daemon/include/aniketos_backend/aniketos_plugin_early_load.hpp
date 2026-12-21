/*
Copyright (C) 2026 ItsJokerZz

This program is free software; you can redistribute it and/or modify it
under the terms of the GNU General Public License as published by the
Free Software Foundation; either version 3, or (at your option) any
later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program; see the file COPYING. If not, see
<http://www.gnu.org/licenses/>.
*/

#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <sys/types.h>
#include <vector>

namespace aniketos::daemon::backend {

class EarlyEntryHold {
public:
  EarlyEntryHold() = default;
  EarlyEntryHold(const EarlyEntryHold &) = delete;
  EarlyEntryHold &operator=(const EarlyEntryHold &) = delete;
  ~EarlyEntryHold();

  bool intercept(pid_t pid, std::string_view title_id, std::string &error);
  bool resume(std::string &error);

private:
  void restore_and_detach(bool resume_target);
  bool write_bytes(const uint8_t *bytes, size_t length);

  pid_t pid_ = -1;
  uintptr_t entry_ = 0;
  uint8_t original_[2] = {};
  int protection_ = 0;
  bool armed_ = false;
  bool attached_ = false;
  bool parked_ = false;
};

bool restart_guard_allows(const std::string &title_id,
                          const std::vector<std::string> &paths);
void restart_guard_note_loaded(const std::string &title_id);

}
