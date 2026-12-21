#include "memdbg/fake_memory.hpp"
#include "memdbg/test.hpp"
#include "table/table.hpp"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <thread>
#include <vector>

using namespace memdbg;

namespace {

void test_stress() {
  FakeMemory memory;
  memory.map(0x1000, std::vector<uint8_t>(0x100), kRead | kWrite, "game");
  memory.map(0x9000, std::vector<uint8_t>(0x100));
  const uint64_t target = 0x1080;
  memory.write(0x1000, &target, sizeof(target));

  AddressTable table;
  table.set_memory(&memory);

  TableEntry guard_entry;
  guard_entry.type = ValueType::U64;
  guard_entry.address = 0x9000;
  table.add(guard_entry);

  TableEntry kept_entry;
  kept_entry.label = "kept";
  kept_entry.type = ValueType::I32;
  kept_entry.pointer = PointerPath{"game", 0, {0x10}};
  kept_entry.active = true;
  kept_entry.frozen_value = "-7";
  table.add(kept_entry);

  std::atomic<bool> stop{false};
  std::atomic<size_t> writes{0};
  std::atomic<size_t> ticks{0};
  std::atomic<size_t> anomalies{0};
  std::vector<std::thread> threads;

  threads.emplace_back([&] {
    while (!stop) {
      const TickReport report = table.tick();
      writes += report.writes;
      ticks++;
    }
  });

  threads.emplace_back([&] {
    for (int i = 0; !stop; i++) {
      TableEntry entry;
      entry.type = static_cast<ValueType>(i % 13);
      entry.length = value_size(entry.type) == 0 ? 8 : 0;
      entry.address = 0x1020 + static_cast<Address>(i % 32);
      entry.active = (i % 2) != 0;
      const uint32_t id = table.add(entry);
      table.edit(id, [&](TableEntry &current) {
        current.label = "entry " + std::to_string(i);
        current.active = !current.active;
      });
      table.move(id, static_cast<size_t>(i) % 4);
      table.write(id, "1");
      if (i % 3 != 0) table.remove(id);
      if (i % 32 == 0) {
        table.import_json(table.export_json("T", "1"), ((i / 32) % 2) != 0);
      }
    }
  });

  threads.emplace_back([&] {
    while (!stop) {
      for (const LiveValue &value : table.read_all()) {
        anomalies += (!value.readable && value.text != "??") ? 1 : 0;
      }
      anomalies += table.entries().size() > kTableMaxEntries ? 1 : 0;
    }
  });

  threads.emplace_back([&] {
    for (int i = 0; !stop; i++) {
      const int32_t value = i;
      memory.write(0x1090, &value, sizeof(value));
      if (i % 50 == 0) {
        memory.unmap(0x1000);
        std::this_thread::yield();
        memory.map(0x1000, std::vector<uint8_t>(0x100), kRead | kWrite, "game");
        memory.write(0x1000, &target, sizeof(target));
      }
      if (i % 500 == 0) {
        table.set_memory(nullptr);
        table.set_memory(&memory);
      }
    }
  });

  std::this_thread::sleep_for(std::chrono::milliseconds(1500));
  stop = true;
  for (std::thread &thread : threads) thread.join();

  uint64_t untouched = 1;
  CHECK(memory.read(0x9000, &untouched, sizeof(untouched)) && untouched == 0);
  CHECK(ticks > 10 && writes > 0 && anomalies == 0);

  uint32_t kept_id = 0;
  for (const TableEntry &entry : table.entries()) {
    if (entry.label == "kept") {
      kept_id = entry.id;
      break;
    }
  }
  CHECK(kept_id != 0 && table.edit(kept_id, [](TableEntry &entry) { entry.active = true; }));
  int32_t value = 0;
  CHECK(table.tick().failed.empty() && memory.read(0x1090, &value, 4) && value == -7);
  std::printf("  stress: %zu ticks, %zu freeze writes, %zu entries\n",
              ticks.load(), writes.load(), table.entries().size());
}

}

TEST_MAIN(test_stress())
