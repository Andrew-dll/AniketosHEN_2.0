#pragma once

#include "memdbg/types.hpp"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace memdbg {

using ValueBytes = std::array<uint8_t, 8>;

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

std::optional<Compare> parse_compare(std::string_view name);

struct ParsedValue {
  ValueBytes bytes{};
  double rounded_tolerance = 0;
};

std::optional<ParsedValue> parse_value(ValueType type, std::string_view text);
std::string format_value(ValueType type, const uint8_t *bytes);

struct ScanQuery {
  Compare compare = Compare::Exact;
  ValueBytes value{};
  ValueBytes value2{};
  double tolerance = 0;
};

enum class Want : uint8_t { Any, Yes, No };

struct RegionFilter {
  Want writable = Want::Yes;
  Want executable = Want::Any;
  Address start = 0;
  Address end = ~Address{0};
  Want graphics = Want::Any;
  bool (*exclude)(const Region &) = nullptr;
};

struct FirstScan {
  ValueType type = ValueType::I32;
  ScanQuery query;
  size_t alignment = 0;
  RegionFilter regions;
};

struct ScanLimits {
  uint64_t max_hits = 10'000'000;
  uint64_t max_ram_bytes = 128ull << 20;
  size_t chunk_size = 4u << 20;
  std::string spill_path;
};

struct ScanControl {
  std::atomic<bool> cancel{false};
  std::atomic<float> progress{0};
  std::atomic<uint64_t> hits{0};
};

enum class ScanStatus : uint8_t { Done, Cancelled, Invalid, Failed };

struct Hit {
  Address address = 0;
  ValueBytes previous{};
};

class Scanner {
public:
  explicit Scanner(MemoryAccess &memory, ScanLimits limits = {})
      : memory_(memory), limits_(std::move(limits)) {}

  ScanStatus first_scan(const FirstScan &scan, ScanControl &control);
  ScanStatus next_scan(const ScanQuery &query, ScanControl &control);
  bool undo();
  void reset();

  bool has_results() const { return current_ != nullptr; }
  uint64_t count() const { return current_ ? current_->count : 0; }
  bool truncated() const { return current_ && current_->truncated; }
  ValueType type() const { return type_; }
  std::vector<Hit> page(uint64_t offset, size_t limit);
  uint64_t ram_bytes() const;

private:
  class Store {
  public:
    Store() = default;
    Store(const Store &) = delete;
    Store &operator=(const Store &) = delete;
    ~Store();

    bool open(const std::string &path);
    bool append(const uint8_t *data, size_t size);
    bool read(uint64_t offset, uint8_t *out, size_t size);
    bool on_file() const { return file_ != nullptr; }
    uint64_t ram_bytes() const { return ram_.size(); }

  private:
    std::deque<uint8_t> ram_;
    std::FILE *file_ = nullptr;
    std::string path_;
  };

  struct Generation {
    std::deque<uint64_t> runs;
    Store values;
    uint64_t count = 0;
    Address next = 0;
    bool truncated = false;
  };

  struct Span {
    size_t offset;
    size_t size;
  };

  struct Segment {
    Address address;
    uint64_t count;
  };

  std::unique_ptr<Generation> make_generation();
  bool emit(Generation &out, Address address, const uint8_t *values, uint64_t hits);
  void read_span(Address address, size_t size);
  void read_split(Address address, size_t size, size_t offset);

  template <class T>
  bool scan_values(Generation &out, const ScanQuery &query, Address address, const uint8_t *now,
                   const uint8_t *before, uint64_t count);
  bool scan_typed(Generation &out, const ScanQuery &query, Address address, const uint8_t *now,
                  const uint8_t *before, uint64_t count);

  MemoryAccess &memory_;
  ScanLimits limits_;
  ValueType type_ = ValueType::I32;
  size_t stride_ = 4;
  unsigned serial_ = 0;
  std::unique_ptr<Generation> current_;
  std::unique_ptr<Generation> previous_;
  std::vector<uint8_t> buffer_;
  std::vector<uint8_t> before_;
  std::vector<Span> spans_;
  std::vector<Segment> segments_;
};

}
