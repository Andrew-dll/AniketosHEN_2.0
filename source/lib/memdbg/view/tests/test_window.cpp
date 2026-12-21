#include "memdbg/fake_memory.hpp"
#include "memdbg/test.hpp"
#include "view/view.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

using namespace memdbg;

static std::vector<uint8_t> make_ramp(size_t size, uint8_t first = 0) {
  std::vector<uint8_t> bytes(size);
  for (size_t i = 0; i < size; i++) bytes[i] = uint8_t(first + i);
  return bytes;
}

static void test_view() {
  FakeMemory memory;
  memory.map(0x10000, make_ramp(0x2000, 1), kRead | kWrite, "anon:a");
  memory.map(0x12000, make_ramp(0x1000, 7), kRead, "libc.prx");
  memory.map(0x14000, make_ramp(0x1000, 9), kWrite, "anon:noread");
  memory.map(0x16000, make_ramp(0x20000), kRead | kWrite, "anon:big");

  {
    memory.reads = 0;
    const ViewWindow window = read_window(memory, 0x10010, 0x100);
    CHECK(window.bytes.size() == 0x100 && window.bytes[0] == 0x11 && window.bytes[0xff] == 0x10);
    CHECK(window.spans.size() == 1 && window.spans[0].readable && window.spans[0].offset == 0 &&
          window.spans[0].length == 0x100);
    CHECK(window.regions.size() == 1 && window.regions[0].name == "anon:a" && window.spans[0].region == 0);
    CHECK(memory.reads == 1 && !window.truncated);
  }
  {
    memory.reads = 0;
    const ViewWindow window = read_window(memory, 0xf000, 0x7000);
    CHECK(window.spans.size() == 6);
    CHECK(!window.spans[0].readable && window.spans[0].region == -1 && window.spans[0].length == 0x1000);
    CHECK(window.spans[1].readable && window.spans[1].offset == 0x1000 && window.spans[1].length == 0x2000);
    CHECK(window.regions[size_t(window.spans[1].region)].name == "anon:a");
    CHECK(window.spans[2].readable && window.spans[2].offset == 0x3000 && window.spans[2].length == 0x1000);
    CHECK(window.regions[size_t(window.spans[2].region)].name == "libc.prx");
    CHECK(!window.spans[3].readable && window.spans[3].region == -1 && window.spans[3].length == 0x1000);
    CHECK(!window.spans[4].readable && window.regions[size_t(window.spans[4].region)].name == "anon:noread");
    CHECK(!window.spans[5].readable && window.spans[5].region == -1 && window.spans[5].offset == 0x6000);
    CHECK(window.bytes[0] == 0 && window.bytes[0x1000] == 1 && window.bytes[0x3000] == 7 &&
          window.bytes[0x5000] == 0);
    CHECK(window.regions.size() == 3 && memory.reads <= 4);
    size_t covered = 0;
    for (const ViewSpan &span : window.spans) {
      CHECK(span.offset == covered);
      covered += span.length;
    }
    CHECK(covered == window.bytes.size());
  }
  {
    const ViewWindow truncated = read_window(memory, 0x16000, 0x20000);
    CHECK(truncated.truncated && truncated.bytes.size() == kViewMaxWindow && truncated.spans.size() == 1 &&
          truncated.spans[0].readable);
    const ViewWindow at_top = read_window(memory, ~0ull - 0xf, 0x100);
    CHECK(at_top.truncated && at_top.bytes.size() == 0x10 && at_top.spans.size() == 1 &&
          !at_top.spans[0].readable);
    const ViewWindow empty = read_window(memory, 0x10000, 0);
    CHECK(empty.bytes.empty() && empty.spans.empty());
  }
  {
    struct Stale final : MemoryAccess {
      FakeMemory &backing;
      explicit Stale(FakeMemory &memory) : backing(memory) {}
      bool read(Address address, void *out, size_t size) override { return backing.read(address, out, size); }
      bool write(Address, const void *, size_t) override { return false; }
      std::vector<Region> regions() override { return {{0x10000, 0x16000, kRead, "anon:stale"}}; }
    } stale(memory);
    memory.reads = 0;
    const ViewWindow window = read_window(stale, 0x11800, 0x3000);
    CHECK(window.spans.size() == 2 && window.spans[0].readable && window.spans[0].length == 0x1800);
    CHECK(!window.spans[1].readable && window.spans[1].length == 0x1800 && window.spans[1].region == 0);
    CHECK(window.bytes[0] == uint8_t(0x1801) && window.bytes[0x800] == 7 && window.bytes[0x1800] == 0);
    CHECK(memory.reads == 5);
  }

  {
    FakeMemory live;
    std::vector<uint8_t> &block = live.map(0x1000, std::vector<uint8_t>(0x100, 0));
    ChangeWatcher watcher(3);
    ChangeReport report = watcher.poll(live, 0x1000, 0x40);
    CHECK(report.changed.empty() && report.ages.size() == 0x40 && report.window.bytes.size() == 0x40);
    block[4] = 1;
    block[5] = 1;
    block[6] = 1;
    block[0x20] = 9;
    report = watcher.poll(live, 0x1000, 0x40);
    CHECK(report.changed.size() == 2 && report.changed[0].offset == 4 && report.changed[0].length == 3);
    CHECK(report.changed[1].offset == 0x20 && report.changed[1].length == 1);
    CHECK(report.ages[4] == 1 && report.ages[6] == 1 && report.ages[7] == 0 && report.ages[0x20] == 1);
    block[5] = 2;
    report = watcher.poll(live, 0x1000, 0x40);
    CHECK(report.changed.size() == 1 && report.changed[0].offset == 5 && report.changed[0].length == 1);
    CHECK(report.ages[4] == 2 && report.ages[5] == 1 && report.ages[6] == 2 && report.ages[0x20] == 2);
    report = watcher.poll(live, 0x1000, 0x40);
    CHECK(report.changed.empty() && report.ages[4] == 3 && report.ages[5] == 2);
    report = watcher.poll(live, 0x1000, 0x40);
    CHECK(report.ages[4] == 0 && report.ages[5] == 3 && report.ages[0x20] == 0);
    report = watcher.poll(live, 0x1000, 0x40);
    CHECK(report.ages[5] == 0);

    block[0x30] = 5;
    report = watcher.poll(live, 0x1000, 0x40);
    block[0x50] = 5;
    report = watcher.poll(live, 0x1020, 0x40);
    CHECK(report.changed.empty() && report.ages[0x10] == 2 && report.ages[0x30] == 0);
    block[0x50] = 6;
    report = watcher.poll(live, 0x1020, 0x40);
    CHECK(report.changed.size() == 1 && report.changed[0].offset == 0x30);

    live.unmap(0x1000);
    report = watcher.poll(live, 0x1020, 0x40);
    CHECK(report.changed.empty() && !report.window.spans[0].readable);
    live.map(0x1000, std::vector<uint8_t>(0x100, 0x77));
    report = watcher.poll(live, 0x1020, 0x40);
    CHECK(report.changed.empty());
    watcher.reset();
    report = watcher.poll(live, 0x1020, 0x40);
    CHECK(report.changed.empty() && report.ages[0x30] == 0);
    report = watcher.poll(live, 0x1000, 1u << 30);
    CHECK(report.ages.size() == kViewMaxWindow && report.window.truncated);
  }
}

static void test_map_cache() {
  struct Counting final : MemoryAccess {
    FakeMemory memory;
    int region_calls = 0;
    bool read(Address address, void *out, size_t size) override { return memory.read(address, out, size); }
    bool write(Address address, const void *data, size_t size) override {
      return memory.write(address, data, size);
    }
    std::vector<Region> regions() override {
      region_calls++;
      return memory.regions();
    }
  } game;
  game.memory.map(0x1000, std::vector<uint8_t>(0x100, 0x11));

  const std::unique_ptr<MemoryAccess> kept = make_map_cache(game, 60000, 0);
  for (int i = 0; i < 20; i++) CHECK(read_window(*kept, 0x1010, 0x20).spans[0].readable);
  CHECK(game.region_calls == 1);
  game.memory.map(0x3000, std::vector<uint8_t>(0x100, 0x33));
  CHECK(!read_window(*kept, 0x3000, 0x10).spans[0].readable && game.region_calls == 1);
  game.memory.unmap(0x1000);
  CHECK(!read_window(*kept, 0x1010, 0x20).spans[0].readable && game.region_calls == 1);
  const ViewWindow window = read_window(*kept, 0x3000, 0x10);
  CHECK(window.spans[0].readable && window.bytes[0] == 0x33 && game.region_calls == 2);
  CHECK(read_window(*kept, 0x1010, 0x20).regions.empty() && game.region_calls == 2);
  const uint8_t byte = 0x44;
  CHECK(kept->write(0x3001, &byte, 1) && read_window(*kept, 0x3000, 0x10).bytes[1] == 0x44 &&
        game.region_calls == 2);

  game.region_calls = 0;
  const std::unique_ptr<MemoryAccess> patient = make_map_cache(game, 60000, 60000);
  read_window(*patient, 0x3000, 0x10);
  game.memory.unmap(0x3000);
  for (int i = 0; i < 5; i++) CHECK(!read_window(*patient, 0x3000, 0x10).spans[0].readable);
  CHECK(game.region_calls == 1);
  game.region_calls = 0;
  const std::unique_ptr<MemoryAccess> always_refresh = make_map_cache(game, 0, 0);
  for (int i = 0; i < 5; i++) read_window(*always_refresh, 0x3000, 0x10);
  CHECK(game.region_calls == 5);
}

TEST_MAIN({
  test_view();
  test_map_cache();
})
