#include "search/search.hpp"

#include "view/view.hpp"

#include <algorithm>
#include <cstring>

namespace memdbg {
namespace {

constexpr size_t kPageSize = 16 * 1024;

template <class Visitor>
bool walkRegions(MemoryAccess &memory, const std::vector<Region> &regions, size_t chunk_size,
                 size_t prefix_size, SearchControl &control, float progress_base,
                 float progress_span, Visitor &&visit) {
  const size_t chunk = std::max(kPageSize, chunk_size / kPageSize * kPageSize);
  uint64_t total = 0;
  uint64_t processed = 0;
  for (const Region &region : regions) total += region.end - region.start;
  std::vector<uint8_t> buffer(prefix_size + chunk);
  uint8_t *data = buffer.data() + prefix_size;
  for (size_t index = 0; index < regions.size(); index++) {
    const Region &region = regions[index];
    for (Address address = region.start; address < region.end;) {
      if (control.cancel) return false;
      const size_t size =
          static_cast<size_t>(std::min<uint64_t>(chunk, region.end - address));
      const Address limit = address + size;
      if (memory.read(address, data, size)) {
        if (!visit(index, address, data, size)) return false;
      } else {
        for (Address page = address; page < limit;) {
          if (control.cancel) return false;
          Address next = page - page % kPageSize + kPageSize;
          if (next > limit || next < page) next = limit;
          const size_t part = static_cast<size_t>(next - page);
          if (memory.read(page, data, part) && !visit(index, page, data, part)) return false;
          page = next;
        }
      }
      address = limit;
      processed += size;
      control.progress = progress_base + progress_span * static_cast<float>(processed) /
                                             static_cast<float>(total);
    }
  }
  control.progress = progress_base + progress_span;
  return true;
}

int findAnchorByte(const BytePattern &pattern) {
  for (size_t i = 0; i < pattern.bytes.size(); i++) {
    if (pattern.mask[i] == 0xFF && pattern.bytes[i] != 0x00 && pattern.bytes[i] != 0xFF)
      return static_cast<int>(i);
  }
  return -1;
}

bool matchesAt(const uint8_t *data, const BytePattern &pattern) {
  for (size_t i = 0; i < pattern.bytes.size(); i++) {
    if ((data[i] & pattern.mask[i]) != pattern.bytes[i]) return false;
  }
  return true;
}

SearchResult runPattern(MemoryAccess &memory, const BytePattern &pattern, size_t leadingNuls,
                        const SearchOptions &options, SearchControl &control) {
  SearchResult result;
  const size_t length = pattern.bytes.size();
  if (length == 0 || length != pattern.mask.size() || length + leadingNuls > kMaxPatternBytes) {
    result.error = "pattern is empty or longer than 1024 bytes";
    return result;
  }
  const int anchor = findAnchorByte(pattern);
  const size_t keep = length - 1 + leadingNuls;
  std::vector<uint8_t> carry(keep + 1);
  size_t carried = 0;
  Address previousEnd = 0;
  const std::vector<Region> regions = filter_regions(memory.regions(), options.filter);
  const bool finished = walkRegions(
      memory, regions, options.chunk_size, keep, control, 0.0f, 1.0f,
      [&](size_t, Address address, uint8_t *data, size_t size) {
        const size_t have = address == previousEnd ? carried : 0;
        std::memcpy(data - have, carry.data(), have);
        const uint8_t *base = data - have;
        const size_t total = have + size;
        size_t at = have > length - 1 ? have - (length - 1) : 0;
        bool more = true;
        while (more && at + length <= total) {
          if (anchor >= 0) {
            const void *found = std::memchr(base + at + anchor, pattern.bytes[anchor],
                                            total - length - at + 1);
            if (!found) break;
            at = static_cast<size_t>(static_cast<const uint8_t *>(found) - base) - anchor;
          }
          bool hit = matchesAt(base + at, pattern);
          if (hit && leadingNuls != 0 && at != 0) {
            hit = at >= leadingNuls &&
                  std::all_of(base + at - leadingNuls, base + at,
                              [](uint8_t byte) { return byte == 0; });
          }
          if (hit) {
            if (result.hits.size() >= options.max_hits) {
              result.truncated = true;
              more = false;
            } else {
              result.hits.push_back(address - have + at);
              control.hits = result.hits.size();
            }
          }
          at++;
        }
        carried = std::min(total, keep);
        std::memcpy(carry.data(), base + total - carried, carried);
        previousEnd = address + size;
        return more;
      });
  result.cancelled = !finished && !result.truncated;
  return result;
}

int hexDigit(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

bool isPatternSeparator(char c) {
  return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == ',';
}

bool decodeUtf8(std::string_view text, std::vector<uint32_t> &out) {
  for (size_t i = 0; i < text.size();) {
    const uint8_t first = static_cast<uint8_t>(text[i]);
    const int extra = first < 0x80               ? 0
                      : (first >> 5) == 6        ? 1
                      : (first >> 4) == 14       ? 2
                      : (first >> 3) == 30       ? 3
                                                 : -1;
    if (extra < 0 || i + extra >= text.size()) return false;
    uint32_t point = extra == 0 ? first : first & (0x3F >> extra);
    for (int k = 1; k <= extra; k++) {
      const uint8_t next = static_cast<uint8_t>(text[i + k]);
      if ((next & 0xC0) != 0x80) return false;
      point = point << 6 | (next & 0x3F);
    }
    static const uint32_t smallest[] = {0, 0x80, 0x800, 0x10000};
    if (point < smallest[extra] || point > 0x10FFFF || (point >= 0xD800 && point <= 0xDFFF))
      return false;
    out.push_back(point);
    i += static_cast<size_t>(extra) + 1;
  }
  return true;
}

bool isAsciiLetter(uint32_t unit) { return (unit | 0x20) >= 'a' && (unit | 0x20) <= 'z'; }

std::optional<Address> findModuleBase(const std::vector<Region> &map, std::string_view name) {
  for (const Region &region : map) {
    if (region.name == name) return region.start;
  }
  return std::nullopt;
}

std::vector<Region> slotRegions(const std::vector<Region> &map, const SearchFilter &filter) {
  std::vector<Region> regions = filter_regions(map, filter);
  for (Region &region : regions) {
    const Address misalignment = region.start & 7;
    if (misalignment != 0) {
      const Address bump = 8 - misalignment;
      region.start = region.end - region.start > bump ? region.start + bump : region.end;
    }
    region.end = std::max(region.start, region.end & ~Address{7});
  }
  return regions;
}

struct PathNode {
  Address slot;
  uint32_t parent;
  uint32_t offset;
};

}

std::vector<Region> filter_regions(const std::vector<Region> &regions, const SearchFilter &filter) {
  std::vector<Region> out;
  out.reserve(regions.size());
  for (const Region &region : regions) {
    if (!(region.protection & kRead)) continue;
    if (filter.writable && *filter.writable != !!(region.protection & kWrite)) continue;
    if (filter.executable && *filter.executable != !!(region.protection & kExecute)) continue;
    if (filter.graphics && *filter.graphics != !!(region.protection & kGraphics)) continue;
    if (filter.exclude && filter.exclude(region)) continue;
    if (region.name.find(filter.name_contains) == std::string::npos) continue;
    Region cut = region;
    cut.start = std::max(cut.start, filter.start);
    cut.end = std::min(cut.end, filter.end);
    if (cut.start < cut.end) out.push_back(std::move(cut));
  }
  std::stable_sort(out.begin(), out.end(),
                   [](const Region &a, const Region &b) { return a.start < b.start; });
  return out;
}

bool is_static_region(const Region &region) {
  const RegionKind kind = region_kind(region);
  return kind == RegionKind::Executable || kind == RegionKind::Library;
}

bool parse_pattern(std::string_view text, BytePattern &out, std::string &error) {
  out = {};
  error.clear();
  bool hasFixedNibble = false;
  for (size_t i = 0; i < text.size();) {
    if (isPatternSeparator(text[i])) {
      i++;
      continue;
    }
    size_t end = i;
    while (end < text.size() && !isPatternSeparator(text[end])) end++;
    const std::string_view token = text.substr(i, end - i);
    i = end;
    uint8_t byte = 0;
    uint8_t mask = 0;
    bool valid = token.size() == 2 || token == "?";
    for (size_t k = 0; valid && k < token.size(); k++) {
      const int digit = hexDigit(token[k]);
      if (digit < 0 && token[k] != '?') {
        valid = false;
        break;
      }
      byte = static_cast<uint8_t>(byte << 4 | (digit < 0 ? 0 : digit));
      mask = static_cast<uint8_t>(mask << 4 | (digit < 0 ? 0x0 : 0xF));
    }
    if (!valid) {
      error = "byte " + std::to_string(out.bytes.size() + 1) + " \"" + std::string(token) +
              "\": expected two characters, each a hex digit or ?";
      return false;
    }
    hasFixedNibble |= mask != 0;
    out.bytes.push_back(byte);
    out.mask.push_back(mask);
  }
  if (out.bytes.empty()) error = "the pattern is empty";
  else if (!hasFixedNibble) error = "the pattern has only wildcards";
  else if (out.bytes.size() > kMaxPatternBytes) error = "the pattern is longer than 1024 bytes";
  else return true;
  return false;
}

SearchResult search_pattern(MemoryAccess &memory, const BytePattern &pattern,
                            const SearchOptions &options, SearchControl &control) {
  return runPattern(memory, pattern, 0, options, control);
}

SearchResult search_text(MemoryAccess &memory, const TextQuery &query, const SearchOptions &options,
                         SearchControl &control) {
  SearchResult invalid;
  std::vector<uint32_t> codePoints;
  if (query.text.empty()) invalid.error = "the text is empty";
  else if (!decodeUtf8(query.text, codePoints)) invalid.error = "the text is not valid UTF-8";
  if (!invalid.error.empty()) return invalid;

  const bool wide = query.encoding == TextEncoding::Utf16LE;
  BytePattern pattern;
  const auto appendUnit = [&](uint32_t unit) {
    const bool fold = !query.case_sensitive && isAsciiLetter(unit);
    pattern.bytes.push_back(static_cast<uint8_t>(fold ? unit & 0xDF : unit));
    pattern.mask.push_back(fold ? 0xDF : 0xFF);
    if (wide) {
      pattern.bytes.push_back(static_cast<uint8_t>(unit >> 8));
      pattern.mask.push_back(0xFF);
    }
  };
  if (wide) {
    for (uint32_t point : codePoints) {
      if (point >= 0x10000) {
        appendUnit(0xD800 + ((point - 0x10000) >> 10));
        appendUnit(0xDC00 + ((point - 0x10000) & 0x3FF));
      } else {
        appendUnit(point);
      }
    }
  } else {
    for (char c : query.text) appendUnit(static_cast<uint8_t>(c));
  }
  if (query.whole_string) appendUnit(0);
  return runPattern(memory, pattern, query.whole_string ? (wide ? 2 : 1) : 0, options, control);
}

PointerResult search_pointers(MemoryAccess &memory, Address target, uint32_t max_offset,
                              const SearchOptions &options, SearchControl &control) {
  PointerResult result;
  const std::vector<Region> regions = slotRegions(memory.regions(), options.filter);
  const bool finished = walkRegions(
      memory, regions, options.chunk_size, 0, control, 0.0f, 1.0f,
      [&](size_t, Address address, uint8_t *data, size_t size) {
        for (size_t slotOffset = 0; slotOffset + 8 <= size; slotOffset += 8) {
          Address value;
          std::memcpy(&value, data + slotOffset, 8);
          if (value > target || target - value > max_offset) continue;
          if (result.hits.size() >= options.max_hits) {
            result.truncated = true;
            return false;
          }
          result.hits.push_back({address + slotOffset, static_cast<uint32_t>(target - value)});
          control.hits = result.hits.size();
        }
        return true;
      });
  result.cancelled = !finished && !result.truncated;
  return result;
}

PointerPathResult search_pointer_paths(MemoryAccess &memory, Address target,
                                       const PointerPathOptions &options, SearchControl &control) {
  PointerPathResult result;
  const int depth = std::clamp(options.depth, 1, kMaxPointerDepth);
  const std::vector<Region> map = memory.regions();
  const std::vector<Region> regions = slotRegions(map, options.filter);
  std::vector<std::vector<PathNode>> levels(1);
  levels[0].push_back({target, 0, 0});
  bool stopped = false;
  bool stoppedByPathLimit = false;

  for (int level = 1; level <= depth && !stopped && !levels[level - 1].empty(); level++) {
    const std::vector<PathNode> &below = levels[level - 1];
    std::vector<PathNode> found;
    const Address highest = below.back().slot;
    const Address lowest =
        below.front().slot > options.max_offset ? below.front().slot - options.max_offset : 0;
    size_t moduleRegion = SIZE_MAX;
    uint32_t module = 0;
    const bool finished = walkRegions(
        memory, regions, options.chunk_size, 0, control,
        static_cast<float>(level - 1) / static_cast<float>(depth),
        1.0f / static_cast<float>(depth),
        [&](size_t regionIndex, Address address, uint8_t *data, size_t size) {
          const bool isStatic = is_static_region(regions[regionIndex]);
          for (size_t slotOffset = 0; slotOffset + 8 <= size; slotOffset += 8) {
            Address value;
            std::memcpy(&value, data + slotOffset, 8);
            if (value < lowest || value > highest) continue;
            const auto next = std::lower_bound(
                below.begin(), below.end(), value,
                [](const PathNode &node, Address wanted) { return node.slot < wanted; });
            for (auto it = next;
                 it != below.end() && it->slot - value <= options.max_offset; ++it) {
              const PathNode node{address + slotOffset,
                                  static_cast<uint32_t>(it - below.begin()),
                                  static_cast<uint32_t>(it->slot - value)};
              if (!isStatic) {
                if (found.size() < options.max_candidates_per_level) found.push_back(node);
                else result.truncated = true;
                continue;
              }
              if (result.paths.size() >= options.max_paths) {
                result.truncated = true;
                stoppedByPathLimit = true;
                return false;
              }
              if (moduleRegion != regionIndex) {
                const std::string &name = regions[regionIndex].name;
                module = 0;
                while (module < result.modules.size() && result.modules[module].name != name)
                  module++;
                if (module == result.modules.size())
                  result.modules.push_back({name, *findModuleBase(map, name)});
                moduleRegion = regionIndex;
              }
              PointerChain path;
              path.module = module;
              path.depth = static_cast<uint32_t>(level);
              path.module_offset = node.slot - result.modules[module].base;
              PathNode step = node;
              for (int k = 0; k < level; k++) {
                path.offsets[k] = step.offset;
                step = levels[level - 1 - k][step.parent];
              }
              result.paths.push_back(path);
              control.hits = result.paths.size();
            }
          }
          return true;
        });
    stopped = !finished;
    levels.push_back(std::move(found));
  }
  result.cancelled = stopped && !stoppedByPathLimit && control.cancel;
  if (!stopped) control.progress = 1.0f;
  return result;
}

bool resolve_pointer_path(MemoryAccess &memory, std::string_view module, uint64_t module_offset,
                          const uint32_t *offsets, size_t depth, Address &out) {
  Address address = module_offset;
  if (!module.empty()) {
    const std::vector<Region> map = memory.regions();
    const std::optional<Address> base = findModuleBase(map, module);
    if (!base) return false;
    address += *base;
  }
  for (size_t k = 0; k < depth; k++) {
    Address value;
    if (!memory.read(address, &value, 8)) return false;
    address = value + offsets[k];
  }
  out = address;
  return true;
}

}
