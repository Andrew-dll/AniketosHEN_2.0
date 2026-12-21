#pragma once

#include "memdbg/types.hpp"

#include <algorithm>
#include <cstring>
#include <optional>
#include <string_view>
#include <utility>

namespace memdbg {

enum class Backend : uint8_t { Mdbg, Dmap };

constexpr Backend backend_for_firmware(uint32_t firmware) {
  const uint32_t major = firmware > 0xFFFFu ? firmware >> 16 : firmware;
  return major >= 0x840u ? Backend::Dmap : Backend::Mdbg;
}

constexpr bool range_ok(Address address, size_t size) {
  return size != 0 && address + size > address;
}

template <class Translate, class Copy>
bool copy_by_pages(Address address, uint8_t *buffer, size_t size, Translate &&translate,
                   Copy &&copy) {
  if (!range_ok(address, size)) return false;
  while (size != 0) {
    uint64_t phys = 0;
    uint64_t limit = 0;
    if (!translate(address, &phys, &limit) || limit <= phys) return false;
    const size_t chunk = static_cast<size_t>(std::min<uint64_t>(size, limit - phys));
    if (!copy(phys, buffer, chunk)) return false;
    address += chunk;
    buffer += chunk;
    size -= chunk;
  }
  return true;
}

struct PhysRun {
  uint64_t phys = 0;
  size_t size = 0;
};

template <class Translate>
bool plan_runs(Address address, size_t size, size_t max_run, Translate &&translate,
               std::vector<PhysRun> &out) {
  out.clear();
  if (!range_ok(address, size) || max_run == 0) return false;
  while (size != 0) {
    uint64_t phys = 0;
    uint64_t limit = 0;
    if (!translate(address, &phys, &limit) || limit <= phys) {
      out.clear();
      return false;
    }
    size_t chunk = static_cast<size_t>(std::min<uint64_t>(size, limit - phys));
    address += chunk;
    size -= chunk;
    if (!out.empty() && out.back().phys + out.back().size == phys && out.back().size < max_run) {
      const size_t joined = std::min(chunk, max_run - out.back().size);
      out.back().size += joined;
      phys += joined;
      chunk -= joined;
    }
    while (chunk != 0) {
      const size_t run = std::min(chunk, max_run);
      out.push_back({phys, run});
      phys += run;
      chunk -= run;
    }
  }
  return true;
}

constexpr uint64_t kPtePresent = 1;
constexpr uint64_t kPteLarge = 0x80;
constexpr uint64_t kPtePhysMask = (1ull << 52) - 1;

template <class ReadPhys>
class PageWalker {
public:
  PageWalker(uint64_t root, ReadPhys read_phys)
      : root_(root & kPtePhysMask & ~0xFFFull),
        read_phys_(std::move(read_phys)),
        entries_(4 * 512) {}

  bool translate(Address va, uint64_t *phys, uint64_t *limit) {
    uint64_t table = root_;
    for (int level = 0;; ++level) {
      const int shift = 39 - 9 * level;
      uint64_t *table_entries = entries_.data() + level * 512;
      if (!cached_[level] || tables_[level] != table) {
        cached_[level] = false;
        if (!read_phys_(table, table_entries, 4096)) return false;
        cached_[level] = true;
        tables_[level] = table;
      }
      const uint64_t entry = table_entries[(va >> shift) & 0x1FF];
      if (!(entry & kPtePresent)) return false;
      if (level == 3 || (entry & kPteLarge)) {
        if (level == 0) return false;
        const uint64_t span = 1ull << shift;
        const uint64_t base = entry & kPtePhysMask & ~(span - 1);
        *phys = base | (va & (span - 1));
        *limit = base + span;
        last_entry_ = entry;
        return true;
      }
      table = entry & kPtePhysMask & ~0xFFFull;
    }
  }

  void forget() {
    for (bool &cached : cached_) cached = false;
  }

  uint64_t last_entry() const { return last_entry_; }

private:
  uint64_t last_entry_ = 0;
  uint64_t root_;
  ReadPhys read_phys_;
  std::vector<uint64_t> entries_;
  uint64_t tables_[4] = {};
  bool cached_[4] = {};
};

constexpr bool copy_is_slow(uint64_t microseconds, size_t bytes) {
  return bytes >= 0x1000 && microseconds * 1024 > 4 * static_cast<uint64_t>(bytes);
}

constexpr size_t kMarkStep = 256u << 10;
constexpr uint64_t kMark = 0x6D656D6462672E21ull;

inline void place_marks(uint8_t *buffer, size_t size) {
  if (size < 8) return;
  for (size_t end = kMarkStep; end <= size - 8; end += kMarkStep)
    std::memcpy(buffer + end - 8, &kMark, 8);
  std::memcpy(buffer + size - 8, &kMark, 8);
}

inline bool marks_gone(const uint8_t *buffer, size_t size) {
  if (size < 8) return false;
  for (size_t end = kMarkStep; end <= size - 8; end += kMarkStep)
    if (std::memcmp(buffer + end - 8, &kMark, 8) == 0) return false;
  return std::memcmp(buffer + size - 8, &kMark, 8) != 0;
}

inline bool covered(const std::vector<Region> &regions, Address address, size_t size,
                    uint32_t needed) {
  if (!range_ok(address, size)) return false;
  const Address end = address + size;
  for (const Region &region : regions) {
    if (region.end <= address) continue;
    if (region.start > address || (region.protection & needed) != needed) return false;
    address = region.end;
    if (address >= end) return true;
  }
  return false;
}

namespace access_detail {
template <class T> T load(const uint8_t *at) {
  T value;
  std::memcpy(&value, at, sizeof(value));
  return value;
}

inline std::string printable(const uint8_t *text, size_t max) {
  size_t length = 0;
  while (length < max && text[length] != 0) {
    if (text[length] < 0x20 || text[length] > 0x7e) return {};
    ++length;
  }
  return std::string(reinterpret_cast<const char *>(text), length);
}
}

constexpr size_t kVmentryStart = 8;
constexpr size_t kVmentryEnd = 16;
constexpr size_t kVmentryOffset = 24;
constexpr size_t kVmentryProtection = 56;
constexpr size_t kVmentryPath = 136;

inline std::vector<Region> parse_vmmap(const uint8_t *data, size_t size,
                                       std::vector<uint64_t> *offsets = nullptr) {
  using access_detail::load;
  std::vector<Region> regions;
  for (size_t at = 0; size - at >= kVmentryProtection + 4;) {
    const int32_t record = load<int32_t>(data + at);
    if (record < static_cast<int32_t>(kVmentryProtection + 4) ||
        static_cast<size_t>(record) > size - at)
      break;
    const size_t record_size = static_cast<size_t>(record);
    Region region;
    region.start = load<uint64_t>(data + at + kVmentryStart);
    region.end = load<uint64_t>(data + at + kVmentryEnd);
    region.protection = load<uint32_t>(data + at + kVmentryProtection) & 7u;
    if (record_size > kVmentryPath) {
      const std::string path =
          access_detail::printable(data + at + kVmentryPath, record_size - kVmentryPath);
      const size_t slash = path.find_last_of('/');
      region.name = slash == std::string::npos ? path : path.substr(slash + 1);
    }
    if (region.end > region.start) {
      regions.push_back(std::move(region));
      if (offsets) offsets->push_back(load<uint64_t>(data + at + kVmentryOffset));
    }
    at += record_size;
  }
  return regions;
}

constexpr size_t kMapEntryNext = 8;
constexpr size_t kMapEntryStart = 0x20;
constexpr size_t kMapEntryEnd = 0x28;
constexpr size_t kMapEntryNameSize = 32;
constexpr size_t kMapEntryFirstFree = kMapEntryEnd + 8;
constexpr size_t kMaxMapEntryBytes = 0x400;

struct MapEntryLayout {
  size_t protection = 0;
  size_t name = 0;
  constexpr size_t bytes() const { return std::max(protection + 1, name + kMapEntryNameSize); }
};

inline size_t map_entry_size(std::vector<uint64_t> addresses) {
  std::sort(addresses.begin(), addresses.end());
  uint64_t min_gap = ~uint64_t{0};
  for (size_t i = 1; i < addresses.size(); ++i)
    min_gap = std::min(min_gap, addresses[i] - addresses[i - 1]);
  return min_gap >= kMapEntryFirstFree + kMapEntryNameSize && min_gap <= kMaxMapEntryBytes
             ? static_cast<size_t>(min_gap)
             : 0;
}

namespace access_detail {
inline int text_length(const uint8_t *text, size_t max) {
  for (size_t i = 0; i < max; ++i) {
    if (text[i] == 0) return static_cast<int>(i);
    if (text[i] < 0x20 || text[i] > 0x7e) return -1;
  }
  return -1;
}
}

inline std::optional<MapEntryLayout> detect_map_entry_layout(
    const std::vector<std::vector<uint8_t>> &records, const std::vector<Region> &map) {
  using access_detail::load;
  constexpr size_t kMinShared = 8;
  constexpr size_t kMinNames = 8;
  if (records.empty()) return std::nullopt;
  const size_t size = records[0].size();
  if (size < kMapEntryFirstFree + kMapEntryNameSize || size > kMaxMapEntryBytes)
    return std::nullopt;

  struct SharedEntry {
    const uint8_t *record;
    uint32_t protection;
  };
  std::vector<SharedEntry> shared;
  uint32_t seen_protections = 0;
  for (const std::vector<uint8_t> &record : records) {
    if (record.size() != size) return std::nullopt;
    const Address start = load<uint64_t>(record.data() + kMapEntryStart);
    const auto found =
        std::lower_bound(map.begin(), map.end(), start,
                         [](const Region &region, Address at) { return region.start < at; });
    if (found == map.end() || found->start != start) continue;
    const uint32_t protection = found->protection & 7u;
    shared.push_back({record.data(), protection});
    seen_protections |= 1u << protection;
  }
  if (shared.size() < kMinShared || shared.size() * 2 < records.size() ||
      !(seen_protections & (seen_protections - 1)))
    return std::nullopt;

  std::optional<size_t> protection;
  for (size_t at = kMapEntryFirstFree; at < size; ++at) {
    const bool matches = std::all_of(shared.begin(), shared.end(), [at](const SharedEntry &entry) {
      return (entry.record[at] & 7u) == entry.protection;
    });
    if (!matches) continue;
    if (protection) return std::nullopt;
    protection = at;
  }
  if (!protection) return std::nullopt;

  std::optional<size_t> name;
  for (size_t at = kMapEntryFirstFree; at + kMapEntryNameSize <= size; ++at) {
    std::vector<std::string_view> names;
    bool is_field = true;
    for (const std::vector<uint8_t> &record : records) {
      const int length = access_detail::text_length(record.data() + at, kMapEntryNameSize);
      if (length < 0) {
        is_field = false;
        break;
      }
      const std::string_view text(reinterpret_cast<const char *>(record.data() + at),
                                  static_cast<size_t>(length));
      if (length >= 2 && names.size() < kMinNames &&
          std::find(names.begin(), names.end(), text) == names.end())
        names.push_back(text);
    }
    if (!is_field || names.size() < kMinNames) continue;
    if (!name) {
      name = at;
    } else if (at >= *name + kMapEntryNameSize) {
      return std::nullopt;
    }
  }
  if (!name || (*protection >= *name && *protection < *name + kMapEntryNameSize))
    return std::nullopt;
  return MapEntryLayout{*protection, *name};
}

constexpr bool kernel_pointer_ok(uint64_t pointer) {
  return pointer >= 0xFFFF800000000000ull && (pointer & 7u) == 0;
}

struct MapEntry {
  uint64_t next = 0;
  Region region;
};

inline MapEntry parse_map_entry(const uint8_t *record, const MapEntryLayout &layout) {
  using access_detail::load;
  MapEntry entry;
  entry.next = load<uint64_t>(record + kMapEntryNext);
  entry.region.start = load<uint64_t>(record + kMapEntryStart);
  entry.region.end = load<uint64_t>(record + kMapEntryEnd);
  entry.region.protection = record[layout.protection] & 7u;
  entry.region.name = access_detail::printable(record + layout.name, kMapEntryNameSize);
  return entry;
}

inline bool names_agree(const std::vector<Region> &map, const std::vector<Region> &kernel) {
  size_t matched = 0;
  for (const Region &entry : kernel) {
    const auto found =
        std::lower_bound(map.begin(), map.end(), entry.start,
                         [](const Region &region, Address start) { return region.start < start; });
    if (found == map.end() || found->start != entry.start) continue;
    if (found->protection != entry.protection) return false;
    ++matched;
  }
  return !kernel.empty() && matched * 2 >= kernel.size();
}

inline bool plausible_map(const std::vector<Region> &regions) {
  if (regions.empty()) return false;
  for (const Region &region : regions)
    if (region.start >= region.end || ((region.start | region.end) & 0xFFFu) ||
        region.end > 0x0000800000000000ull)
      return false;
  return true;
}

inline void apply_names(std::vector<Region> &regions, const std::vector<Region> &named) {
  for (Region &region : regions) {
    if (!region.name.empty()) continue;
    for (const Region &other : named)
      if (other.start == region.start) {
        region.name = other.name;
        break;
      }
  }
}

inline std::vector<Region> normalize_regions(std::vector<Region> regions) {
  std::sort(regions.begin(), regions.end(),
            [](const Region &a, const Region &b) { return a.start < b.start; });
  std::vector<Region> out;
  for (Region &region : regions) {
    if (region.end <= region.start) continue;
    if (!out.empty() && out.back().end == region.start &&
        out.back().protection == region.protection && out.back().name == region.name)
      out.back().end = region.end;
    else
      out.push_back(std::move(region));
  }
  return out;
}

constexpr uint64_t kPteWriteThrough = 0x08;
constexpr uint64_t kPteCacheDisable = 0x10;
constexpr bool pte_is_graphics(uint64_t entry) {
  return (entry & (kPteWriteThrough | kPteCacheDisable)) != 0;
}

class GraphicsMarks {
public:
  static constexpr size_t kProbePages = 64;

  template <class EntryAt>
  void mark(std::vector<Region> &regions, const std::vector<uint64_t> &offsets,
            EntryAt &&entry_at) {
    std::vector<Known> next;
    for (size_t i = 0; i < regions.size(); ++i) {
      Region &region = regions[i];
      const Known key{region.start, region.end, i < offsets.size() ? offsets[i] : 0, false};
      const auto found =
          std::lower_bound(known_.begin(), known_.end(), key.start,
                           [](const Known &known, Address start) { return known.start < start; });
      std::optional<bool> graphics;
      if (found != known_.end() && found->start == key.start && found->end == key.end &&
          found->offset == key.offset) {
        graphics = found->graphics;
      } else if ((region.protection & kRead) && region.end > region.start) {
        const uint64_t span = region.end - region.start;
        const uint64_t pages = std::min<uint64_t>(kProbePages, (span - 1) / 0x1000 + 1);
        for (uint64_t page = 0; page < pages; ++page) {
          const uint64_t entry = entry_at(region.start + page * 0x1000);
          if (entry) {
            graphics = pte_is_graphics(entry);
            break;
          }
        }
      }
      if (!graphics) continue;
      if (*graphics) region.protection |= kGraphics;
      next.push_back({key.start, key.end, key.offset, *graphics});
    }
    std::sort(next.begin(), next.end(),
              [](const Known &a, const Known &b) { return a.start < b.start; });
    known_ = std::move(next);
  }

private:
  struct Known {
    Address start;
    Address end;
    uint64_t offset;
    bool graphics;
  };
  std::vector<Known> known_;
};

constexpr size_t kAppInfoTitleId = 16;
constexpr size_t kAppInfoTitleIdSize = 14;
constexpr size_t kAppInfoBytes = 128;

inline std::string title_id_from_app_info(const uint8_t *info) {
  std::string id = access_detail::printable(info + kAppInfoTitleId, kAppInfoTitleIdSize - 1);
  for (char c : id) {
    if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'))) return {};
  }
  return id;
}

inline bool is_game_title(const std::string &title_id) {
  return !title_id.empty() && title_id.compare(0, 4, "NPXS") != 0;
}

inline bool is_game(const ProcessInfo &process) { return is_game_title(process.title_id); }

inline void games_first(std::vector<ProcessInfo> &processes) {
  std::stable_partition(processes.begin(), processes.end(), is_game);
}

}
