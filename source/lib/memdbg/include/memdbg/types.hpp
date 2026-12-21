#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace memdbg {

using Address = uint64_t;

enum class ValueType : uint8_t {
  I8,
  U8,
  I16,
  U16,
  I32,
  U32,
  I64,
  U64,
  F32,
  F64,
  Bytes,
  Utf8,
  Utf16,
};

constexpr size_t value_size(ValueType type) {
  switch (type) {
  case ValueType::I8:
  case ValueType::U8:
    return 1;
  case ValueType::I16:
  case ValueType::U16:
    return 2;
  case ValueType::I32:
  case ValueType::U32:
  case ValueType::F32:
    return 4;
  case ValueType::I64:
  case ValueType::U64:
  case ValueType::F64:
    return 8;
  default:
    return 0;
  }
}

enum Protection : uint32_t {
  kRead = 1,
  kWrite = 2,
  kExecute = 4,
  kGraphics = 8,
};

struct Region {
  Address start = 0;
  Address end = 0;
  uint32_t protection = 0;
  std::string name;
};

struct ProcessInfo {
  int pid = 0;
  std::string name;
  std::string title_id;
};

class MemoryAccess {
public:
  virtual ~MemoryAccess() = default;
  virtual bool read(Address address, void *out, size_t size) = 0;
  virtual bool write(Address address, const void *data, size_t size) = 0;
  virtual std::vector<Region> regions() = 0;
};

class ProcessSource {
public:
  virtual ~ProcessSource() = default;
  virtual std::vector<ProcessInfo> list() = 0;
  virtual std::unique_ptr<MemoryAccess> open(int pid) = 0;
};

}
