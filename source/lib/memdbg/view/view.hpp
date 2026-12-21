#pragma once

#include "memdbg/types.hpp"

#include <string_view>

namespace memdbg {

constexpr size_t kViewMaxWindow = 64 * 1024;

struct ViewSpan {
  size_t offset = 0;
  size_t length = 0;
  bool readable = false;
  int region = -1;
};

struct ViewWindow {
  Address address = 0;
  std::vector<uint8_t> bytes;
  std::vector<ViewSpan> spans;
  std::vector<Region> regions;
  bool truncated = false;
};

ViewWindow read_window(MemoryAccess &memory, Address address, size_t size);

std::unique_ptr<MemoryAccess> make_map_cache(MemoryAccess &memory, int fresh_ms = 2000, int retry_ms = 1000);

struct ChangeRange {
  size_t offset = 0;
  size_t length = 0;
};

struct ChangeReport {
  ViewWindow window;
  std::vector<ChangeRange> changed;
  std::vector<uint8_t> ages;
};

class ChangeWatcher {
public:
  explicit ChangeWatcher(uint8_t fade_polls = 8) : fade_(fade_polls ? fade_polls : 1) {}
  ChangeReport poll(MemoryAccess &memory, Address address, size_t size);
  void reset();

private:
  uint8_t fade_;
  Address address_ = 0;
  std::vector<uint8_t> previous_;
  std::vector<uint8_t> known_;
  std::vector<uint8_t> ages_;
};

constexpr size_t kInspectTextBytes = 32;
constexpr size_t kInspectHexBytes = 16;

struct InspectField {
  std::string name;
  std::string text;
  std::string detail;
  bool readable = false;
};

struct Inspection {
  Address address = 0;
  size_t available = 0;
  std::vector<InspectField> fields;
};

Inspection inspect(MemoryAccess &memory, Address address);

enum class RegionKind : uint8_t { Executable, Library, Heap, Stack, Other };

RegionKind region_kind(const Region &region);

struct RegionGroup {
  RegionKind kind = RegionKind::Other;
  std::string name;
  Address start = 0;
  Address end = 0;
  uint64_t size = 0;
  uint32_t protection = 0;
  std::vector<uint32_t> members;
};

struct RegionSummary {
  std::vector<RegionGroup> groups;
  uint64_t total_bytes = 0;
  uint64_t readable_bytes = 0;
  uint64_t writable_bytes = 0;
};

RegionSummary summarize_regions(const std::vector<Region> &regions);

struct Module {
  std::string name;
  RegionKind kind = RegionKind::Library;
  Address base = 0;
  Address end = 0;
  uint64_t size = 0;
  uint32_t protection = 0;
  uint32_t regions = 0;
};

struct ModuleMap {
  struct Piece {
    Address start = 0;
    Address end = 0;
    uint32_t module = 0;
  };
  std::vector<Module> modules;
  std::vector<Piece> pieces;
};

ModuleMap map_modules(const std::vector<Region> &regions);
const Module *module_at(const ModuleMap &map, Address address);
std::string module_relative(const ModuleMap &map, Address address);
const Module *find_module(const ModuleMap &map, std::string_view name);

enum class ScanPreset : uint8_t { GameData, Writable, Code, Readable };

bool is_system_region(const Region &region);
bool in_preset(const Region &region, ScanPreset preset);
std::vector<Region> preset_regions(const std::vector<Region> &regions, ScanPreset preset);

std::string describe_address(const std::vector<Region> &regions, Address address);

struct AddressResult {
  bool ok = false;
  Address address = 0;
  std::string error;
};

AddressResult parse_address(std::string_view text, MemoryAccess &memory);

}
