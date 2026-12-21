#pragma once

#include "memdbg/types.hpp"

#include <atomic>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace memdbg::api {

class JobControl {
public:
  bool cancelled() const { return cancel_.load(std::memory_order_relaxed); }
  void report(double fraction, uint64_t found) {
    progress_.store(fraction, std::memory_order_relaxed);
    found_.store(found, std::memory_order_relaxed);
  }
  void cancel() { cancel_.store(true, std::memory_order_relaxed); }
  double progress() const { return progress_.load(std::memory_order_relaxed); }
  uint64_t found() const { return found_.load(std::memory_order_relaxed); }

private:
  std::atomic<bool> cancel_{false};
  std::atomic<double> progress_{0};
  std::atomic<uint64_t> found_{0};
};

struct JobResult {
  bool ok = true;
  std::string error;
};

enum class Compare : uint8_t {
  Exact,
  Not,
  Greater,
  Less,
  Between,
  Unknown,
  Changed,
  Unchanged,
  Increased,
  Decreased,
  IncreasedBy,
  DecreasedBy
};

struct RegionFilter {
  std::optional<bool> writable;
  std::optional<bool> executable;
  std::optional<bool> graphics;
  bool system = true;
  Address start = 0;
  Address end = UINT64_MAX;
};

struct ScanRequest {
  ValueType type = ValueType::I32;
  Compare compare = Compare::Exact;
  std::vector<uint8_t> value;
  std::vector<uint8_t> value2;
  uint32_t alignment = 1;
  std::optional<double> tolerance;
  int decimals = 0;
  RegionFilter regions;
};

struct ScanHit {
  Address address = 0;
  std::vector<uint8_t> previous;
};

class ScanService {
public:
  virtual ~ScanService() = default;
  virtual JobResult first(const ScanRequest &request, JobControl &control) = 0;
  virtual JobResult next(const ScanRequest &request, JobControl &control) = 0;
  virtual bool undo() = 0;
  virtual void reset() = 0;
  virtual uint64_t count() = 0;
  virtual bool truncated() = 0;
  virtual std::vector<ScanHit> results(uint64_t offset, size_t limit) = 0;
};

enum class FreezeMode : uint8_t { Exact, NeverDecrease, NeverIncrease };

struct TableEntry {
  uint64_t id = 0;
  std::string label;
  bool has_pointer = false;
  std::string module;
  Address base = 0;
  std::vector<int64_t> offsets;
  Address address = 0;
  bool resolved = true;
  ValueType type = ValueType::I32;
  uint32_t length = 0;
  bool frozen = false;
  std::vector<uint8_t> frozen_value;
  FreezeMode freeze_mode = FreezeMode::Exact;
};

struct TablePatch {
  std::optional<std::string> label;
  std::optional<ValueType> type;
  std::optional<uint32_t> length;
  std::optional<bool> frozen;
  std::optional<std::vector<uint8_t>> frozen_value;
  std::optional<FreezeMode> freeze_mode;
};

class TableService {
public:
  virtual ~TableService() = default;
  virtual std::vector<TableEntry> list() = 0;
  virtual uint64_t add(const TableEntry &entry, std::string &error) = 0;
  virtual bool update(uint64_t id, const TablePatch &patch) = 0;
  virtual bool remove(uint64_t id) = 0;
};

struct SearchHit {
  Address address = 0;
  Address value = 0;
  std::string module;
  uint64_t module_offset = 0;
  std::vector<uint32_t> offsets;
};

class SearchService {
public:
  virtual ~SearchService() = default;
  virtual JobResult pattern(const std::vector<uint8_t> &bytes, const std::vector<uint8_t> &mask,
                            const RegionFilter &regions, JobControl &control) = 0;
  virtual JobResult text(const std::string &text, bool utf16, bool case_sensitive,
                         const RegionFilter &regions, JobControl &control) = 0;
  virtual JobResult pointers(Address target, uint64_t max_offset, const RegionFilter &regions,
                             JobControl &control) = 0;
  virtual JobResult paths(Address target, uint64_t max_offset, int depth,
                          const RegionFilter &regions, JobControl &control) = 0;
  virtual void reset() = 0;
  virtual uint64_t count() = 0;
  virtual bool truncated() = 0;
  virtual std::vector<SearchHit> results(uint64_t offset, size_t limit) = 0;
};

struct ByteRange {
  uint32_t offset = 0;
  uint32_t length = 0;
};

struct MemoryWindow {
  std::vector<uint8_t> bytes;
  std::vector<ByteRange> readable;
};

struct WindowChanges {
  MemoryWindow window;
  std::vector<ByteRange> changed;
  bool first = false;
};

class ViewService {
public:
  virtual ~ViewService() = default;
  virtual MemoryWindow read(Address address, uint32_t size) = 0;
  virtual WindowChanges changes(Address address, uint32_t size) = 0;
};

class Backend {
public:
  virtual ~Backend() = default;
  virtual std::unique_ptr<ScanService> make_scan(MemoryAccess &memory) = 0;
  virtual std::unique_ptr<TableService> make_table(MemoryAccess &memory) = 0;
  virtual std::unique_ptr<SearchService> make_search(MemoryAccess &memory) = 0;
  virtual std::unique_ptr<ViewService> make_view(MemoryAccess &memory) = 0;
};

}
