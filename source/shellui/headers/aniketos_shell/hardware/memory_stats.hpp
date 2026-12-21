#pragma once

namespace AniketosShell::Memory {

struct Stats {
  bool valid = false;
  bool whole_system_memory = false;
  int total_mb = 0;
  int used_mb = 0;
  int free_mb = 0;
};

bool ReadSystem(Stats &out);

}
