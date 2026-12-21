#pragma once

#include "memdbg/types.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace memdbg {

class FakeMemory final : public MemoryAccess {
public:
  std::vector<uint8_t> &map(Address start, std::vector<uint8_t> bytes,
                            uint32_t protection = kRead | kWrite,
                            std::string name = "") {
    std::lock_guard<std::mutex> lock(mutex_);
    blocks_.erase(std::remove_if(blocks_.begin(), blocks_.end(),
                                 [start](const Block &b) { return b.start == start; }),
                  blocks_.end());
    blocks_.push_back({start, std::move(bytes), protection, std::move(name)});
    std::sort(blocks_.begin(), blocks_.end(),
              [](const Block &a, const Block &b) { return a.start < b.start; });
    auto block = std::find_if(blocks_.begin(), blocks_.end(),
                              [start](const Block &b) { return b.start == start; });
    return block->bytes;
  }

  void unmap(Address start) {
    std::lock_guard<std::mutex> lock(mutex_);
    blocks_.erase(std::remove_if(blocks_.begin(), blocks_.end(),
                                 [start](const Block &b) { return b.start == start; }),
                  blocks_.end());
  }

  bool read(Address address, void *out, size_t size) override {
    std::lock_guard<std::mutex> lock(mutex_);
    reads++;
    const Block *block = find(address, size);
    if (!block || !(block->protection & kRead)) {
      return false;
    }
    if (size != 0) {
      std::memcpy(out, block->bytes.data() + static_cast<size_t>(address - block->start), size);
    }
    return true;
  }

  bool write(Address address, const void *data, size_t size) override {
    std::lock_guard<std::mutex> lock(mutex_);
    Block *block = find(address, size);
    if (!block || !(block->protection & kWrite)) {
      return false;
    }
    if (size != 0) {
      std::memcpy(block->bytes.data() + static_cast<size_t>(address - block->start), data, size);
    }
    return true;
  }

  std::vector<Region> regions() override {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<Region> out;
    out.reserve(blocks_.size());
    for (const Block &block : blocks_) {
      out.push_back(
          {block.start, block.start + block.bytes.size(), block.protection, block.name});
    }
    return out;
  }

  size_t reads = 0;

private:
  struct Block {
    Address start;
    std::vector<uint8_t> bytes;
    uint32_t protection;
    std::string name;
  };

  Block *find(Address address, size_t size) {
    for (Block &block : blocks_) {
      if (address < block.start) {
        return nullptr;
      }
      const Address offset = address - block.start;
      if (offset <= block.bytes.size() &&
          size <= block.bytes.size() - static_cast<size_t>(offset)) {
        return &block;
      }
    }
    return nullptr;
  }

  std::mutex mutex_;
  std::vector<Block> blocks_;
};

}
