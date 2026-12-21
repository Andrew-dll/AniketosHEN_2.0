#pragma once

#include "memdbg/types.hpp"

#include <atomic>
#include <optional>
#include <string_view>

namespace memdbg {

struct SearchControl {
  std::atomic<bool> cancel{false};
  std::atomic<float> progress{0};
  std::atomic<uint64_t> hits{0};
};

struct SearchFilter {
  std::optional<bool> writable;
  std::optional<bool> executable;
  Address start = 0;
  Address end = ~Address{0};
  std::string name_contains;
  std::optional<bool> graphics;
  bool (*exclude)(const Region &) = nullptr;
};

std::vector<Region> filter_regions(const std::vector<Region> &regions, const SearchFilter &filter);

bool is_static_region(const Region &region);

struct SearchOptions {
  SearchFilter filter;
  size_t max_hits = 100000;
  size_t chunk_size = 4u << 20;
};

struct SearchResult {
  std::vector<Address> hits;
  bool truncated = false;
  bool cancelled = false;
  std::string error;
};

constexpr size_t kMaxPatternBytes = 1024;

struct BytePattern {
  std::vector<uint8_t> bytes;
  std::vector<uint8_t> mask;
};

bool parse_pattern(std::string_view text, BytePattern &out, std::string &error);

SearchResult search_pattern(MemoryAccess &memory, const BytePattern &pattern,
                            const SearchOptions &options, SearchControl &control);

enum class TextEncoding : uint8_t { Utf8, Utf16LE };

struct TextQuery {
  std::string text;
  TextEncoding encoding = TextEncoding::Utf8;
  bool case_sensitive = true;
  bool whole_string = false;
};

SearchResult search_text(MemoryAccess &memory, const TextQuery &query, const SearchOptions &options,
                         SearchControl &control);

struct PointerHit {
  Address slot = 0;
  uint32_t offset = 0;
};

struct PointerResult {
  std::vector<PointerHit> hits;
  bool truncated = false;
  bool cancelled = false;
};

PointerResult search_pointers(MemoryAccess &memory, Address target, uint32_t max_offset,
                              const SearchOptions &options, SearchControl &control);

constexpr int kMaxPointerDepth = 8;

struct PointerPathOptions {
  SearchFilter filter;
  uint32_t max_offset = 0x1000;
  int depth = 3;
  size_t max_candidates_per_level = 100000;
  size_t max_paths = 10000;
  size_t chunk_size = 4u << 20;
};

struct PointerModule {
  std::string name;
  Address base = 0;
};

struct PointerChain {
  uint32_t module = 0;
  uint32_t depth = 0;
  uint64_t module_offset = 0;
  uint32_t offsets[kMaxPointerDepth] = {};
};

struct PointerPathResult {
  std::vector<PointerModule> modules;
  std::vector<PointerChain> paths;
  bool truncated = false;
  bool cancelled = false;
};

PointerPathResult search_pointer_paths(MemoryAccess &memory, Address target,
                                       const PointerPathOptions &options, SearchControl &control);

bool resolve_pointer_path(MemoryAccess &memory, std::string_view module, uint64_t module_offset,
                          const uint32_t *offsets, size_t depth, Address &out);

}
