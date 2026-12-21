#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <sys/types.h>

namespace aniketos::cheats {

class IMemoryBackend {
public:
  virtual ~IMemoryBackend() = default;

  virtual int read(pid_t pid, uint64_t addr, void *buf, size_t len) = 0;
  virtual int write(pid_t pid, uint64_t addr, const void *buf, size_t len) = 0;
  virtual int mapCodeCave(pid_t pid, uint64_t addr, size_t len) = 0;
};

class MemoryBackendFactory {
public:
  static std::unique_ptr<IMemoryBackend> create(uint32_t fw_major);
};

}
