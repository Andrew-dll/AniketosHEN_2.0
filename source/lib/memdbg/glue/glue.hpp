#pragma once

#include "server/api.hpp"

#include <cstdint>
#include <memory>
#include <string>

namespace memdbg {

struct GlueOptions {
  std::string spill_dir;
  uint64_t spill_cap_bytes = 16ull << 30;
  uint64_t max_ram_bytes = 64ull << 20;
  uint64_t max_blob_hits = 100000;
  int tick_ms = 100;
};

std::unique_ptr<api::Backend> make_backend(GlueOptions options = {});

}
