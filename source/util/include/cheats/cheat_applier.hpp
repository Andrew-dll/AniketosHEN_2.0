#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "cheats/cheat_engine.h"
#include "util_platform.h"

namespace aniketos::cheats {

class CheatApplier {
public:
  int toggle(const game_context_t &game, aniketos_cheat_file_t &file, int index,
             std::string &status, const std::string &source_key = {});

  void clearOwnership();

private:
  struct ActiveRange {
    pid_t pid = 0;
    uint64_t start = 0;
    size_t length = 0;
    std::string owner;
    std::string source_key;
    int cheat_index = -1;
    std::string cheat_name;
  };

  std::vector<ActiveRange> active_ranges_;
};

}
