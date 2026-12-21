#include "memdbg/fake_memory.hpp"
#include "memdbg/test.hpp"
#include "table/table.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

using namespace memdbg;

namespace {

template <typename T> void write_value(FakeMemory &memory, Address address, T value) {
  memory.write(address, &value, sizeof(value));
}

template <typename T> T read_value(FakeMemory &memory, Address address) {
  T value{};
  memory.read(address, &value, sizeof(value));
  return value;
}

TableEntry make_entry(ValueType type, Address address, uint32_t length = 0) {
  TableEntry entry;
  entry.type = type;
  entry.address = address;
  entry.length = length;
  return entry;
}

LiveValue find_live(AddressTable &table, uint32_t id) {
  for (const LiveValue &value : table.read_all())
    if (value.id == id) return value;
  return {};
}

void test_entries() {
  AddressTable table;
  std::string error;
  const uint32_t number_id = table.add(make_entry(ValueType::I32, 0x1000));
  const uint32_t text_id = table.add(make_entry(ValueType::Utf8, 0x1000, 8));
  const uint32_t float_id = table.add(make_entry(ValueType::F32, 0x1000));
  CHECK(number_id && text_id && float_id && number_id != text_id && text_id != float_id);
  CHECK(!table.add(make_entry(ValueType::Utf8, 0x1000, 0), &error) && error == "bad length");
  CHECK(!table.add(make_entry(ValueType::Utf16, 0x1000, 3)) &&
        !table.add(make_entry(ValueType::Bytes, 0, kTableMaxValueLength + 1)));
  TableEntry invalid = make_entry(ValueType::I32, 0);
  invalid.label = "\xff";
  CHECK(!table.add(invalid));
  invalid.label.clear();
  invalid.frozen_value = "abc";
  CHECK(!table.add(invalid));

  CHECK(table.move(float_id, 0) && table.entries()[0].id == float_id &&
        table.entries()[2].id == text_id);
  CHECK(table.move(float_id, 99) && table.entries()[2].id == float_id && !table.move(999, 0));
  CHECK(table.edit(number_id, [](TableEntry &entry) {
    entry.label = "Health";
    entry.id = 77;
  }));
  CHECK(table.get(number_id) && table.get(number_id)->label == "Health" && !table.get(77));
  CHECK(!table.edit(
      number_id, [](TableEntry &entry) { entry.type = ValueType::Bytes; }, &error));
  CHECK(table.get(number_id)->type == ValueType::I32 && !table.edit(999, [](TableEntry &) {}));
  CHECK(table.remove(text_id) && !table.remove(text_id) && table.entries().size() == 2);
  CHECK(table.add(make_entry(ValueType::U8, 0)) > float_id);

  AddressTable full;
  for (size_t i = 0; i < kTableMaxEntries; i++) full.add(make_entry(ValueType::U8, i));
  CHECK(!full.add(make_entry(ValueType::U8, 0), &error) && error == "table full");
}

void test_live_values() {
  FakeMemory memory;
  memory.map(0x1000, std::vector<uint8_t>(64));
  AddressTable table;
  const uint32_t number_id = table.add(make_entry(ValueType::I32, 0x1000));
  const uint32_t name_id = table.add(make_entry(ValueType::Utf16, 0x1010, 16));
  const uint32_t outside_id = table.add(make_entry(ValueType::U64, 0x103c));
  CHECK(find_live(table, number_id).text == "??" && !find_live(table, number_id).readable);
  std::string error;
  CHECK(!table.write(number_id, "5", &error) && error == "not attached");

  table.set_memory(&memory);
  CHECK(table.write(number_id, "-42") && read_value<int32_t>(memory, 0x1000) == -42);
  CHECK(find_live(table, number_id).text == "-42" &&
        find_live(table, number_id).address == 0x1000);
  CHECK(table.write(name_id, "Zoë 🎮") && find_live(table, name_id).text == "Zoë 🎮");
  CHECK(table.write(name_id, "ab") && find_live(table, name_id).text == "ab" &&
        read_value<uint16_t>(memory, 0x1014) == 0);
  CHECK(!table.write(number_id, "1.5", &error) && error == "value does not fit the type");
  CHECK(!table.write(name_id, "123456789") && !table.write(999, "1"));
  CHECK(find_live(table, outside_id).text == "??" &&
        find_live(table, outside_id).broken_step == -1);
  CHECK(!table.write(outside_id, "1", &error) && error == "address is not readable");
  CHECK(table.read_all().size() == 3);
}

void test_pointer_paths() {
  FakeMemory memory;
  memory.map(0x400000, std::vector<uint8_t>(0x100), kRead | kWrite | kExecute, "eboot.bin");
  memory.map(0x500000, std::vector<uint8_t>(0x100), kRead | kWrite, "eboot.bin");
  memory.map(0x10000, std::vector<uint8_t>(0x100));
  memory.map(0x20000, std::vector<uint8_t>(0x100));
  write_value<uint64_t>(memory, 0x400020, 0x10000);
  write_value<uint64_t>(memory, 0x10010, 0x20040);
  write_value<int32_t>(memory, 0x20038, 1234);

  AddressTable table;
  table.set_memory(&memory);
  TableEntry entry = make_entry(ValueType::I32, 0);
  entry.pointer = PointerPath{"eboot.bin", 0x20, {0x10, -8}};
  const uint32_t module_id = table.add(entry);
  entry.pointer = PointerPath{"", 0x400020, {0x10, -8}};
  const uint32_t address_id = table.add(entry);
  entry.pointer = PointerPath{"", 0x20038, {}};
  const uint32_t direct_id = table.add(entry);
  for (uint32_t id : {module_id, address_id, direct_id}) {
    const LiveValue value = find_live(table, id);
    CHECK(value.readable && value.text == "1234" && value.address == 0x20038 &&
          value.broken_step == -1);
  }
  CHECK(table.write(module_id, "77") && read_value<int32_t>(memory, 0x20038) == 77);

  entry.pointer = PointerPath{"libnone.prx", 0x20, {0x10}};
  const LiveValue missing_module = find_live(table, table.add(entry));
  CHECK(!missing_module.readable && missing_module.text == "??" &&
        missing_module.broken_step == 0);
  entry.pointer = PointerPath{"", 0x999000, {0x10, -8}};
  CHECK(find_live(table, table.add(entry)).broken_step == 1);
  write_value<uint64_t>(memory, 0x10010, 0xdead0000);
  CHECK(find_live(table, module_id).broken_step == -1 && !find_live(table, module_id).readable);
  write_value<uint64_t>(memory, 0x400020, 0xdead0000);
  const LiveValue broken = find_live(table, module_id);
  CHECK(broken.broken_step == 2 && broken.address == 0 && broken.text == "??");
  CHECK(!table.write(module_id, "1"));

  entry.pointer = PointerPath{"", 0, std::vector<int64_t>(kTableMaxOffsets + 1, 0)};
  CHECK(!table.add(entry));

  struct CountingMemory final : MemoryAccess {
    FakeMemory &memory;
    int region_calls = 0;
    explicit CountingMemory(FakeMemory &target) : memory(target) {}
    bool read(Address address, void *out, size_t size) override {
      return memory.read(address, out, size);
    }
    bool write(Address address, const void *data, size_t size) override {
      return memory.write(address, data, size);
    }
    std::vector<Region> regions() override {
      region_calls++;
      return memory.regions();
    }
  } counting(memory);
  write_value<uint64_t>(memory, 0x400020, 0x10000);
  write_value<uint64_t>(memory, 0x10010, 0x20040);
  AddressTable cached_table;
  cached_table.set_memory(&counting);
  entry.pointer = PointerPath{"eboot.bin", 0x20, {0x10, -8}};
  entry.active = true;
  const uint32_t frozen_id = cached_table.add(entry);
  entry.active = false;
  entry.pointer = PointerPath{"eboot.bin", 0x28, {}};
  cached_table.add(entry);
  entry.pointer = PointerPath{"libnone.prx", 0, {}};
  const uint32_t missing_id = cached_table.add(entry);
  for (int i = 0; i < 50; i++) {
    cached_table.tick();
    cached_table.read_all();
  }
  CHECK(counting.region_calls == 2);
  CHECK(find_live(cached_table, frozen_id).readable &&
        find_live(cached_table, frozen_id).address == 0x20038 &&
        find_live(cached_table, missing_id).broken_step == 0);
  cached_table.set_memory(&counting);
  CHECK(find_live(cached_table, frozen_id).readable && counting.region_calls == 4);
}

void test_freeze() {
  FakeMemory memory;
  memory.map(0x1000, std::vector<uint8_t>(64));
  AddressTable table;
  table.set_memory(&memory);
  write_value<int32_t>(memory, 0x1000, 100);
  write_value<int32_t>(memory, 0x1004, 50);
  const uint32_t health_id = table.add(make_entry(ValueType::I32, 0x1000));
  const uint32_t idle_id = table.add(make_entry(ValueType::I32, 0x1004));

  CHECK(table.tick().writes == 0 && table.tick().failed.empty());
  CHECK(table.edit(health_id, [](TableEntry &entry) { entry.active = true; }));
  TickReport report = table.tick();
  CHECK(report.writes == 0 && report.failed.empty() &&
        table.get(health_id)->frozen_value == "100");
  write_value<int32_t>(memory, 0x1000, 60);
  write_value<int32_t>(memory, 0x1004, 7);
  report = table.tick();
  CHECK(report.writes == 1 && read_value<int32_t>(memory, 0x1000) == 100);
  CHECK(read_value<int32_t>(memory, 0x1004) == 7);
  CHECK(table.tick().writes == 0);

  CHECK(table.edit(idle_id, [](TableEntry &entry) { entry.frozen_value = "999"; }));
  CHECK(table.tick().writes == 0 && read_value<int32_t>(memory, 0x1004) == 7);

  CHECK(table.write(health_id, "250") && table.tick().writes == 0 &&
        read_value<int32_t>(memory, 0x1000) == 250);
  write_value<int32_t>(memory, 0x1000, 1);
  CHECK(table.tick().writes == 1 && read_value<int32_t>(memory, 0x1000) == 250);

  table.edit(health_id, [](TableEntry &entry) { entry.mode = FreezeMode::NeverDecrease; });
  write_value<int32_t>(memory, 0x1000, 300);
  CHECK(table.tick().writes == 0 && read_value<int32_t>(memory, 0x1000) == 300);
  write_value<int32_t>(memory, 0x1000, 290);
  CHECK(table.tick().writes == 1 && read_value<int32_t>(memory, 0x1000) == 300);

  table.edit(health_id, [](TableEntry &entry) {
    entry.mode = FreezeMode::NeverIncrease;
    entry.frozen_value = "-5";
  });
  write_value<int32_t>(memory, 0x1000, -9);
  CHECK(table.tick().writes == 0 && table.get(health_id)->frozen_value == "-9");
  write_value<int32_t>(memory, 0x1000, 4);
  CHECK(table.tick().writes == 1 && read_value<int32_t>(memory, 0x1000) == -9);

  table.edit(health_id, [](TableEntry &entry) { entry.active = false; });
  write_value<int32_t>(memory, 0x1000, 4);
  CHECK(table.tick().writes == 0 && read_value<int32_t>(memory, 0x1000) == 4);

  TableEntry speed = make_entry(ValueType::F32, 0x1010);
  speed.active = true;
  speed.frozen_value = "0.1";
  speed.mode = FreezeMode::NeverDecrease;
  table.add(speed);
  TableEntry name = make_entry(ValueType::Utf8, 0x1020, 8);
  name.active = true;
  name.frozen_value = "żółw";
  name.mode = FreezeMode::NeverIncrease;
  const uint32_t name_id = table.add(name);
  CHECK(table.tick().writes == 2 && read_value<float>(memory, 0x1010) == 0.1f &&
        table.tick().writes == 0);
  write_value<float>(memory, 0x1010, 0.05f);
  write_value<uint8_t>(memory, 0x1020, 'x');
  CHECK(table.tick().writes == 2 && read_value<float>(memory, 0x1010) == 0.1f);
  CHECK(find_live(table, name_id).text == "żółw");
}

void test_memory_comes_and_goes() {
  FakeMemory memory;
  memory.map(0x1000, std::vector<uint8_t>(16));
  memory.map(0x3000, std::vector<uint8_t>(16), kRead | kWrite, "game");
  AddressTable table;
  table.set_memory(&memory);
  TableEntry direct = make_entry(ValueType::U16, 0x1000);
  direct.active = true;
  direct.frozen_value = "9";
  const uint32_t direct_id = table.add(direct);
  TableEntry path = make_entry(ValueType::U16, 0);
  path.pointer = PointerPath{"game", 0, {4}};
  path.active = true;
  const uint32_t path_id = table.add(path);
  const uint32_t passive_id = table.add(make_entry(ValueType::U16, 0x5000));

  TickReport report = table.tick();
  CHECK(report.writes == 1 && report.failed == std::vector<uint32_t>({path_id}));
  CHECK(!table.get(path_id)->frozen_value && passive_id);

  memory.unmap(0x1000);
  memory.unmap(0x3000);
  const size_t reads_before = memory.reads;
  for (int i = 0; i < 50; i++) {
    report = table.tick();
    CHECK(report.writes == 0 &&
          report.failed == std::vector<uint32_t>({direct_id, path_id}));
  }
  CHECK(memory.reads - reads_before <= 100);
  CHECK(table.get(direct_id)->active && table.get(direct_id)->frozen_value == "9");

  table.set_memory(nullptr);
  report = table.tick();
  CHECK(report.writes == 0 && report.failed.size() == 2 &&
        table.read_all()[0].text == "??");

  table.set_memory(&memory);
  memory.map(0x1000, std::vector<uint8_t>(16));
  memory.map(0x3000, std::vector<uint8_t>(16), kRead | kWrite, "game");
  memory.map(0x7000, std::vector<uint8_t>(16));
  write_value<uint64_t>(memory, 0x3000, 0x7000);
  write_value<uint16_t>(memory, 0x7004, 31);
  report = table.tick();
  CHECK(report.writes == 1 && report.failed.empty() &&
        read_value<uint16_t>(memory, 0x1000) == 9);
  CHECK(table.get(path_id)->frozen_value == "31");
  write_value<uint16_t>(memory, 0x7004, 2);
  CHECK(table.tick().writes == 1 && read_value<uint16_t>(memory, 0x7004) == 31);

  memory.unmap(0x1000);
  FakeMemory read_only_memory;
  struct NoWriteMemory final : MemoryAccess {
    FakeMemory &memory;
    explicit NoWriteMemory(FakeMemory &target) : memory(target) {}
    bool read(Address address, void *out, size_t size) override {
      return memory.read(address, out, size);
    }
    bool write(Address, const void *, size_t) override { return false; }
    std::vector<Region> regions() override { return memory.regions(); }
  } no_write(read_only_memory);
  read_only_memory.map(0x1000, std::vector<uint8_t>(16));
  table.set_memory(&no_write);
  report = table.tick();
  CHECK(report.writes == 0 &&
        report.failed == std::vector<uint32_t>({direct_id, path_id}));
}

}

TEST_MAIN({
  test_entries();
  test_live_values();
  test_pointer_paths();
  test_freeze();
  test_memory_comes_and_goes();
})
