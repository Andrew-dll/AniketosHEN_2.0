#pragma once

#include "memdbg/fake_memory.hpp"
#include "search/search.hpp"
#include "server/api.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <map>
#include <memory>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace memdbg::api {

struct FakeKnobs {
  std::atomic<int> steps{1};
  std::atomic<int> step_ms{0};
  std::atomic<bool> fail{false};
  std::atomic<uint64_t> max_hits{1000};
  std::atomic<int> running{0};
};

inline bool fake_work(const FakeKnobs &knobs, JobControl &control) {
  const int steps = knobs.steps.load();
  for (int i = 0; i < steps; i++) {
    if (control.cancelled()) return false;
    control.report(static_cast<double>(i) / steps, 0);
    const int delay_ms = knobs.step_ms.load();
    if (delay_ms > 0) std::this_thread::sleep_for(std::chrono::milliseconds(delay_ms));
  }
  return !control.cancelled();
}

struct FakeRunning {
  explicit FakeRunning(FakeKnobs &knobs) : knobs_(knobs) { knobs_.running.fetch_add(1); }
  ~FakeRunning() { knobs_.running.fetch_sub(1); }
  FakeKnobs &knobs_;
};

inline bool fake_region_wanted(const Region &region, const RegionFilter &filter) {
  if (region.end <= region.start || (region.protection & kRead) == 0) return false;
  if (filter.writable && *filter.writable != ((region.protection & kWrite) != 0)) return false;
  if (filter.executable && *filter.executable != ((region.protection & kExecute) != 0)) return false;
  if (filter.graphics && *filter.graphics != ((region.protection & kGraphics) != 0)) return false;
  return region.start < filter.end && region.end > filter.start;
}

template <typename Visit>
void fake_walk(MemoryAccess &memory, const RegionFilter &filter, size_t step, Visit visit) {
  if (step == 0) return;
  for (const Region &region : memory.regions()) {
    if (!fake_region_wanted(region, filter)) continue;
    std::vector<uint8_t> bytes(static_cast<size_t>(region.end - region.start));
    if (!memory.read(region.start, bytes.data(), bytes.size())) continue;
    for (size_t at = 0; at < bytes.size(); at += step) {
      const Address address = region.start + at;
      if (address >= filter.start && address < filter.end)
        visit(address, bytes.size() - at, bytes.data() + at);
    }
  }
}

inline uint64_t fake_number(const uint8_t *data, size_t size) {
  uint64_t out = 0;
  if (size != 0) std::memcpy(&out, data, size < 8 ? size : 8);
  return out;
}

template <typename T>
T fake_scalar(const uint8_t *data) {
  T value{};
  std::memcpy(&value, data, sizeof(value));
  return value;
}

inline int fake_compare_value(ValueType type, const uint8_t *a, const uint8_t *b) {
  const auto order = [](auto x, auto y) { return x < y ? -1 : x > y ? 1 : 0; };
  switch (type) {
  case ValueType::I8: return order(fake_scalar<int8_t>(a), fake_scalar<int8_t>(b));
  case ValueType::U8: return order(fake_scalar<uint8_t>(a), fake_scalar<uint8_t>(b));
  case ValueType::I16: return order(fake_scalar<int16_t>(a), fake_scalar<int16_t>(b));
  case ValueType::U16: return order(fake_scalar<uint16_t>(a), fake_scalar<uint16_t>(b));
  case ValueType::I32: return order(fake_scalar<int32_t>(a), fake_scalar<int32_t>(b));
  case ValueType::U32: return order(fake_scalar<uint32_t>(a), fake_scalar<uint32_t>(b));
  case ValueType::I64: return order(fake_scalar<int64_t>(a), fake_scalar<int64_t>(b));
  case ValueType::U64: return order(fake_scalar<uint64_t>(a), fake_scalar<uint64_t>(b));
  case ValueType::F32: return order(fake_scalar<float>(a), fake_scalar<float>(b));
  case ValueType::F64: return order(fake_scalar<double>(a), fake_scalar<double>(b));
  default: return 0;
  }
}

class FakeScan final : public ScanService {
public:
  FakeScan(MemoryAccess &memory, FakeKnobs &knobs) : memory_(memory), knobs_(knobs) {}

  JobResult first(const ScanRequest &request, JobControl &control) override {
    FakeRunning running(knobs_);
    reset();
    if (knobs_.fail) return {false, "fake failure"};
    if (!fake_work(knobs_, control)) return {};
    last = request;
    const size_t fixed_size = value_size(request.type);
    size_ = fixed_size != 0 ? fixed_size : request.value.size();
    std::vector<ScanHit> hits;
    bool truncated = false;
    const uint64_t max_hits = knobs_.max_hits.load();
    fake_walk(memory_, request.regions, request.alignment, [&](Address address, size_t left, const uint8_t *data) {
      if (left < size_ || !matches(request, data, nullptr)) return;
      if (static_cast<uint64_t>(hits.size()) >= max_hits) truncated = true;
      else hits.push_back({address, std::vector<uint8_t>(data, data + size_)});
    });
    hits_ = std::move(hits);
    truncated_ = truncated;
    control.report(1, hits_.size());
    return {};
  }

  JobResult next(const ScanRequest &request, JobControl &control) override {
    FakeRunning running(knobs_);
    if (knobs_.fail) return {false, "fake failure"};
    if (!fake_work(knobs_, control)) return {};
    last = request;
    std::vector<ScanHit> kept;
    std::vector<uint8_t> now(size_);
    for (const ScanHit &hit : hits_) {
      if (!memory_.read(hit.address, now.data(), size_)) continue;
      if (matches(request, now.data(), hit.previous.data())) kept.push_back({hit.address, now});
    }
    undo_ = std::move(hits_);
    has_undo_ = true;
    hits_ = std::move(kept);
    control.report(1, hits_.size());
    return {};
  }

  bool undo() override {
    if (!has_undo_) return false;
    hits_ = std::move(undo_);
    undo_.clear();
    has_undo_ = false;
    return true;
  }

  void reset() override {
    hits_.clear();
    undo_.clear();
    has_undo_ = false;
    truncated_ = false;
  }

  uint64_t count() override { return hits_.size(); }
  bool truncated() override { return truncated_; }

  std::vector<ScanHit> results(uint64_t offset, size_t limit) override {
    std::vector<ScanHit> out;
    for (uint64_t i = offset; i < static_cast<uint64_t>(hits_.size()) && out.size() < limit; i++)
      out.push_back(hits_[static_cast<size_t>(i)]);
    return out;
  }

  ScanRequest last;

private:
  bool matches(const ScanRequest &request, const uint8_t *now, const uint8_t *before) const {
    const uint64_t value = fake_number(now, size_);
    const uint64_t wanted = fake_number(request.value.data(), request.value.size());
    const uint64_t old = before ? fake_number(before, size_) : 0;
    const bool same_bytes = size_ != 0 && request.value.size() == size_ &&
                            std::memcmp(now, request.value.data(), size_) == 0;
    switch (request.compare) {
    case Compare::Exact: return same_bytes;
    case Compare::Not: return !same_bytes;
    case Compare::Greater: return value > wanted;
    case Compare::Less: return value < wanted;
    case Compare::Between:
      return value >= wanted && value <= fake_number(request.value2.data(), request.value2.size());
    case Compare::Unknown: return true;
    case Compare::Changed: return before && size_ != 0 && std::memcmp(now, before, size_) != 0;
    case Compare::Unchanged: return before && size_ != 0 && std::memcmp(now, before, size_) == 0;
    case Compare::Increased: return value > old;
    case Compare::Decreased: return value < old;
    case Compare::IncreasedBy: return value == old + wanted;
    case Compare::DecreasedBy: return value == old - wanted;
    }
    return false;
  }

  MemoryAccess &memory_;
  FakeKnobs &knobs_;
  size_t size_ = 0;
  std::vector<ScanHit> hits_;
  std::vector<ScanHit> undo_;
  bool has_undo_ = false;
  bool truncated_ = false;
};

class FakeTable final : public TableService {
public:
  explicit FakeTable(MemoryAccess &memory) : memory_(memory) {}

  std::vector<TableEntry> list() override {
    for (TableEntry &entry : entries_) {
      if (entry.has_pointer) {
        Address address = entry.base;
        entry.resolved = entry.module.empty();
        if (!entry.resolved) {
          for (const Region &region : memory_.regions()) {
            if (region.name == entry.module) {
              address += region.start;
              entry.resolved = true;
              break;
            }
          }
        }
        for (const int64_t offset : entry.offsets) {
          if (!entry.resolved) break;
          Address pointer = 0;
          entry.resolved = memory_.read(address, &pointer, sizeof(pointer));
          address = pointer + static_cast<Address>(offset);
        }
        entry.address = entry.resolved ? address : 0;
      }
      if (entry.frozen && entry.resolved) {
        bool write = true;
        const size_t fixed = value_size(entry.type);
        if (entry.freeze_mode != FreezeMode::Exact && fixed != 0 &&
            entry.frozen_value.size() == fixed) {
          uint8_t current[8] = {};
          if (!memory_.read(entry.address, current, fixed)) {
            write = false;
          } else {
            const int order = fake_compare_value(entry.type, current, entry.frozen_value.data());
            if ((entry.freeze_mode == FreezeMode::NeverDecrease && order > 0) ||
                (entry.freeze_mode == FreezeMode::NeverIncrease && order < 0)) {
              entry.frozen_value.assign(current, current + fixed);
              write = false;
            }
          }
        }
        if (write)
          memory_.write(entry.address, entry.frozen_value.data(), entry.frozen_value.size());
      }
    }
    return entries_;
  }

  uint64_t add(const TableEntry &entry, std::string &error) override {
    if (entry.label == "refuse") {
      error = "fake refusal";
      return 0;
    }
    TableEntry stored = entry;
    stored.id = next_id_++;
    if (!stored.frozen) stored.frozen_value.clear();
    const uint64_t id = stored.id;
    entries_.push_back(std::move(stored));
    return id;
  }

  bool update(uint64_t id, const TablePatch &patch) override {
    for (TableEntry &entry : entries_) {
      if (entry.id != id) continue;
      if (patch.label) entry.label = *patch.label;
      if (patch.type) entry.type = *patch.type;
      if (patch.length) entry.length = *patch.length;
      if (patch.frozen) entry.frozen = *patch.frozen;
      if (patch.frozen_value) entry.frozen_value = *patch.frozen_value;
      if (patch.freeze_mode) entry.freeze_mode = *patch.freeze_mode;
      if (!entry.frozen) entry.frozen_value.clear();
      return true;
    }
    return false;
  }

  bool remove(uint64_t id) override {
    for (auto it = entries_.begin(); it != entries_.end(); ++it) {
      if (it->id == id) {
        entries_.erase(it);
        return true;
      }
    }
    return false;
  }

private:
  MemoryAccess &memory_;
  std::vector<TableEntry> entries_;
  uint64_t next_id_ = 1;
};

class FakeSearch final : public SearchService {
public:
  FakeSearch(MemoryAccess &memory, FakeKnobs &knobs) : memory_(memory), knobs_(knobs) {}

  JobResult pattern(const std::vector<uint8_t> &bytes, const std::vector<uint8_t> &mask,
                    const RegionFilter &regions, JobControl &control) override {
    reset();
    if (bytes.empty() || mask.size() != bytes.size()) return {false, "bad pattern"};
    return run(control, regions, 1, [&](size_t left, const uint8_t *data, SearchHit &) {
      if (left < bytes.size()) return false;
      for (size_t i = 0; i < bytes.size(); i++)
        if ((data[i] & mask[i]) != (bytes[i] & mask[i])) return false;
      return true;
    });
  }

  JobResult text(const std::string &query, bool utf16, bool case_sensitive,
                 const RegionFilter &regions, JobControl &control) override {
    reset();
    if (query.empty()) return {false, "bad text"};
    const size_t width = utf16 ? 2 : 1;
    if (query.size() > static_cast<size_t>(-1) / width) return {false, "bad text"};
    const auto fold = [&](uint8_t c) {
      return !case_sensitive && c >= 'A' && c <= 'Z' ? static_cast<uint8_t>(c + 32) : c;
    };
    return run(control, regions, 1, [&](size_t left, const uint8_t *data, SearchHit &) {
      if (left < query.size() * width) return false;
      for (size_t i = 0; i < query.size(); i++)
        if (fold(data[i * width]) != fold(static_cast<uint8_t>(query[i])) ||
            (utf16 && data[i * width + 1] != 0))
          return false;
      return true;
    });
  }

  JobResult pointers(Address target, uint64_t max_offset, const RegionFilter &regions,
                     JobControl &control) override {
    reset();
    return run(control, regions, sizeof(Address), [&](size_t left, const uint8_t *data, SearchHit &hit) {
      if (left < sizeof(hit.value)) return false;
      std::memcpy(&hit.value, data, sizeof(hit.value));
      return hit.value <= target && target - hit.value <= max_offset;
    });
  }

  JobResult paths(Address target, uint64_t max_offset, int depth, const RegionFilter &regions,
                  JobControl &control) override {
    FakeRunning running(knobs_);
    reset();
    if (knobs_.fail) return {false, "fake failure"};
    if (!fake_work(knobs_, control)) return {};
    PointerPathOptions options;
    options.filter.writable = regions.writable;
    options.filter.executable = regions.executable;
    options.filter.graphics = regions.graphics;
    options.filter.start = regions.start;
    options.filter.end = regions.end;
    options.max_offset = static_cast<uint32_t>(std::min<uint64_t>(max_offset, UINT32_MAX));
    options.depth = depth;
    options.max_paths = static_cast<size_t>(std::min<uint64_t>(knobs_.max_hits.load(), 10000));
    SearchControl engine;
    const PointerPathResult found = search_pointer_paths(memory_, target, options, engine);
    hits_.clear();
    truncated_ = found.truncated;
    for (const PointerChain &path : found.paths) {
      if (path.module >= found.modules.size()) continue;
      const PointerModule &module = found.modules[path.module];
      hits_.push_back({module.base + path.module_offset, 0, module.name, path.module_offset,
                       std::vector<uint32_t>(path.offsets, path.offsets + path.depth)});
    }
    control.report(1, hits_.size());
    return {};
  }

  void reset() override {
    hits_.clear();
    truncated_ = false;
  }
  uint64_t count() override { return hits_.size(); }
  bool truncated() override { return truncated_; }

  std::vector<SearchHit> results(uint64_t offset, size_t limit) override {
    std::vector<SearchHit> out;
    for (uint64_t i = offset; i < static_cast<uint64_t>(hits_.size()) && out.size() < limit; i++)
      out.push_back(hits_[static_cast<size_t>(i)]);
    return out;
  }

private:
  template <typename Match>
  JobResult run(JobControl &control, const RegionFilter &regions, size_t step, Match match) {
    FakeRunning running(knobs_);
    if (knobs_.fail) return {false, "fake failure"};
    if (!fake_work(knobs_, control)) return {};
    hits_.clear();
    truncated_ = false;
    const uint64_t max_hits = knobs_.max_hits.load();
    fake_walk(memory_, regions, step, [&](Address address, size_t left, const uint8_t *data) {
      SearchHit hit{address, 0, {}, 0, {}};
      if (!match(left, data, hit)) return;
      if (static_cast<uint64_t>(hits_.size()) >= max_hits) truncated_ = true;
      else hits_.push_back(std::move(hit));
    });
    control.report(1, hits_.size());
    return {};
  }

  MemoryAccess &memory_;
  FakeKnobs &knobs_;
  std::vector<SearchHit> hits_;
  bool truncated_ = false;
};

class FakeView final : public ViewService {
public:
  explicit FakeView(MemoryAccess &memory) : memory_(memory) {}

  MemoryWindow read(Address address, uint32_t size) override {
    MemoryWindow window;
    window.bytes.resize(size);
    for (const Region &region : memory_.regions()) {
      const Address from = std::max(region.start, address);
      if (from >= region.end) continue;
      const Address offset = from - address;
      if (offset >= static_cast<Address>(size)) continue;
      const Address bytes_left = static_cast<Address>(size) - offset;
      const uint32_t length = static_cast<uint32_t>(std::min(region.end - from, bytes_left));
      if (!memory_.read(from, window.bytes.data() + offset, length)) continue;
      const uint32_t range_offset = static_cast<uint32_t>(offset);
      if (!window.readable.empty() &&
          window.readable.back().offset + window.readable.back().length == range_offset)
        window.readable.back().length += length;
      else
        window.readable.push_back({range_offset, length});
    }
    return window;
  }

  WindowChanges changes(Address address, uint32_t size) override {
    WindowChanges out;
    out.window = read(address, size);
    const auto key = std::make_pair(address, size);
    const auto previous = seen_.find(key);
    out.first = previous == seen_.end();
    if (!out.first) {
      for (uint32_t i = 0; i < size; i++) {
        if (previous->second[i] == out.window.bytes[i]) continue;
        if (!out.changed.empty() && out.changed.back().offset + out.changed.back().length == i)
          out.changed.back().length++;
        else
          out.changed.push_back({i, 1});
      }
    }
    seen_.clear();
    seen_[key] = out.window.bytes;
    return out;
  }

private:
  MemoryAccess &memory_;
  std::map<std::pair<Address, uint32_t>, std::vector<uint8_t>> seen_;
};

class FakeBackend final : public Backend {
public:
  std::unique_ptr<ScanService> make_scan(MemoryAccess &memory) override {
    return std::make_unique<FakeScan>(memory, knobs);
  }
  std::unique_ptr<TableService> make_table(MemoryAccess &memory) override {
    return std::make_unique<FakeTable>(memory);
  }
  std::unique_ptr<SearchService> make_search(MemoryAccess &memory) override {
    return std::make_unique<FakeSearch>(memory, knobs);
  }
  std::unique_ptr<ViewService> make_view(MemoryAccess &memory) override {
    return std::make_unique<FakeView>(memory);
  }
  FakeKnobs knobs;
};

class FakeProcesses final : public ProcessSource {
public:
  void add(ProcessInfo info, MemoryAccess *memory) { processes_.push_back({std::move(info), memory}); }

  std::vector<ProcessInfo> list() override {
    std::vector<ProcessInfo> out;
    out.reserve(processes_.size());
    for (const Process &process : processes_) out.push_back(process.info);
    return out;
  }

  std::unique_ptr<MemoryAccess> open(int pid) override {
    for (const Process &process : processes_) {
      if (process.info.pid == pid && process.memory != nullptr)
        return std::make_unique<Handle>(*process.memory);
    }
    return nullptr;
  }

private:
  class Handle final : public MemoryAccess {
  public:
    explicit Handle(MemoryAccess &memory) : memory_(memory) {}
    bool read(Address address, void *out, size_t size) override { return memory_.read(address, out, size); }
    bool write(Address address, const void *data, size_t size) override {
      return memory_.write(address, data, size);
    }
    std::vector<Region> regions() override { return memory_.regions(); }

  private:
    MemoryAccess &memory_;
  };

  struct Process {
    ProcessInfo info;
    MemoryAccess *memory = nullptr;
  };

  std::vector<Process> processes_;
};

}
