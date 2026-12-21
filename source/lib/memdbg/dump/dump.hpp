#pragma once

#include "memdbg/types.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>

namespace memdbg {

using DumpProgress = std::function<bool(uint64_t done)>;

struct DumpResult {
  uint64_t written = 0;
  uint64_t unreadable = 0;
  bool cancelled = false;
  std::string error;
};

DumpResult dump_range(MemoryAccess &memory, Address start, Address end, const std::string &path,
                      const DumpProgress &progress = {}, size_t chunk_size = 1u << 20);

std::string dump_file_name(std::string_view owner, std::string_view label, Address start, Address end);

}
