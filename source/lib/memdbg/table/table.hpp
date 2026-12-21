#pragma once

#include "memdbg/types.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace memdbg {

constexpr size_t kTableMaxEntries = 1024;
constexpr size_t kTableMaxValueLength = 4096;
constexpr size_t kTableMaxOffsets = 16;
constexpr size_t kTableMaxLabel = 256;
constexpr size_t kTableMaxDocument = 4u << 20;

bool table_parse_value(ValueType type, size_t length, std::string_view text,
                       std::vector<uint8_t> &out);
std::string table_format_value(ValueType type, const uint8_t *data, size_t size);
int table_compare_values(ValueType type, const uint8_t *a, const uint8_t *b);
bool table_valid_utf8(std::string_view text);
void table_append_utf8(std::string &out, uint32_t code_point);

enum class FreezeMode : uint8_t { Exact, NeverDecrease, NeverIncrease };

struct PointerPath {
  std::string module;
  Address base = 0;
  std::vector<int64_t> offsets;
};

struct TableEntry {
  uint32_t id = 0;
  std::string label;
  ValueType type = ValueType::I32;
  uint32_t length = 0;
  Address address = 0;
  std::optional<PointerPath> pointer;
  bool active = false;
  std::optional<std::string> frozen_value;
  FreezeMode mode = FreezeMode::Exact;
};

struct LiveValue {
  uint32_t id = 0;
  Address address = 0;
  bool readable = false;
  int broken_step = -1;
  std::string text;
};

struct TickReport {
  size_t writes = 0;
  std::vector<uint32_t> failed;
};

struct ImportReport {
  bool ok = false;
  std::string error;
  std::string title_id;
  std::string game_version;
  size_t imported = 0;
  std::vector<std::string> skipped;
};

class AddressTable {
public:
  void set_memory(MemoryAccess *memory);

  uint32_t add(TableEntry entry, std::string *error = nullptr);
  bool edit(uint32_t id, const std::function<void(TableEntry &)> &change,
            std::string *error = nullptr);
  bool remove(uint32_t id);
  bool move(uint32_t id, size_t index);
  std::vector<TableEntry> entries() const;
  std::optional<TableEntry> get(uint32_t id) const;

  std::vector<LiveValue> read_all();
  bool write(uint32_t id, std::string_view text, std::string *error = nullptr);

  TickReport tick();

  std::string export_json(std::string_view title_id, std::string_view game_version) const;
  ImportReport import_json(std::string_view document, bool replace = true);

private:
  struct Read;
  Read read_entry(const TableEntry &entry);
  bool module_start(const std::string &name, Address &start);
  TableEntry *find(uint32_t id);

  struct ModuleStart {
    Address start = 0;
    bool found = false;
    int64_t asked_ms = 0;
  };
  std::map<std::string, ModuleStart> module_starts_;

  mutable std::mutex mutex_;
  MemoryAccess *memory_ = nullptr;
  std::vector<TableEntry> entries_;
  uint32_t next_id_ = 1;
};

}
