#include "memdbg/fake_memory.hpp"
#include "memdbg/test.hpp"
#include "search/search.hpp"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <string>
#include <utility>
#include <vector>

using namespace memdbg;

namespace {

constexpr size_t kPage = 16 * 1024;

class HoleyMemory final : public MemoryAccess {
public:
  Address start = 0x100000;
  std::vector<uint8_t> bytes;
  std::vector<Address> holes;
  SearchControl *cancelControl = nullptr;
  size_t cancelAfter = 0;
  size_t reads = 0;

  bool read(Address address, void *out, size_t size) override {
    if (cancelControl && ++reads > cancelAfter) cancelControl->cancel = true;
    if (address < start || address - start > bytes.size() ||
        size > bytes.size() - static_cast<size_t>(address - start))
      return false;
    for (Address hole : holes) {
      if (address < hole + kPage && hole < address + size) return false;
    }
    std::memcpy(out, bytes.data() + static_cast<size_t>(address - start), size);
    return true;
  }

  bool write(Address, const void *, size_t) override { return false; }

  std::vector<Region> regions() override { return {{start, start + bytes.size(), kRead, ""}}; }

  void put(size_t offset, std::initializer_list<uint8_t> data) {
    std::copy(data.begin(), data.end(), bytes.begin() + static_cast<std::ptrdiff_t>(offset));
  }
};

BytePattern makePattern(const char *text) {
  BytePattern pattern;
  std::string error;
  CHECK(parse_pattern(text, pattern, error));
  return pattern;
}

std::vector<Address> findMatches(MemoryAccess &memory, const char *text,
                                 SearchOptions options = {}) {
  SearchControl control;
  options.chunk_size = kPage;
  return search_pattern(memory, makePattern(text), options, control).hits;
}

void testParse() {
  BytePattern pattern;
  std::string error;
  CHECK(parse_pattern(" 48 8b ?? 05 1? ?F ? ", pattern, error));
  CHECK((pattern.bytes == std::vector<uint8_t>{0x48, 0x8B, 0, 0x05, 0x10, 0x0F, 0}));
  CHECK((pattern.mask == std::vector<uint8_t>{0xFF, 0xFF, 0, 0xFF, 0xF0, 0x0F, 0}));
  for (const char *bad : {"", "   ", "?? ??", "4", "48 8", "488B", "GG", "48 0x8B", "4?? 12"}) {
    error.clear();
    CHECK(!parse_pattern(bad, pattern, error) && !error.empty());
  }
  CHECK(!parse_pattern("48 zz", pattern, error) &&
        error.find("byte 2") != std::string::npos);
  std::string huge;
  for (size_t i = 0; i <= kMaxPatternBytes; i++) huge += "11 ";
  CHECK(!parse_pattern(huge, pattern, error));
}

void testMatching() {
  FakeMemory memory;
  std::vector<uint8_t> first(3 * kPage, 0xEE);
  std::vector<uint8_t> second(kPage, 0xEE);
  const auto put = [](std::vector<uint8_t> &to, size_t at,
                      std::initializer_list<uint8_t> data) {
    std::copy(data.begin(), data.end(), to.begin() + static_cast<std::ptrdiff_t>(at));
  };
  put(first, 0, {0x48, 0x8B, 0x77, 0x05, 0x1A});
  put(first, kPage - 2, {0x48, 0x8B, 0x00, 0x05, 0x1F});
  put(first, 2 * kPage, {0x48, 0x8B, 0x01, 0x05, 0x2A});
  put(first, 3 * kPage - 3, {0x48, 0x8B, 0x02});
  put(second, 0, {0x05, 0x10});
  put(second, kPage - 5, {0x48, 0x8B, 0x03, 0x05, 0x11});
  put(second, 100, {0x48, 0x8B, 0x03, 0x05});
  memory.map(0x10000, first);
  memory.map(0x10000 + first.size(), second, kRead | kExecute, "libc.prx");
  memory.map(0x90000, first, 0);
  const Address secondBase = 0x10000 + first.size();
  CHECK((findMatches(memory, "48 8B ?? 05 1?") ==
         std::vector<Address>{0x10000, 0x10000 + kPage - 2, secondBase - 3, secondBase + kPage - 5}));
  CHECK(memory.reads < 20);
  CHECK(findMatches(memory, "4? ?B ?? ?5 1?").size() == 4);
  CHECK((findMatches(memory, "?? ?? 77 05") == std::vector<Address>{0x10000}));

  SearchOptions options;
  options.filter.executable = true;
  CHECK((findMatches(memory, "48 8B ?? 05 1?", options) ==
         std::vector<Address>{secondBase + kPage - 5}));
  options.filter = {};
  options.filter.writable = true;
  CHECK(findMatches(memory, "48 8B ?? 05 1?", options).size() == 2);
  options.filter = {};
  options.filter.name_contains = "libc";
  CHECK(findMatches(memory, "48 8B ?? 05 1?", options).size() == 1);
  options.filter = {};
  options.filter.graphics = false;
  memory.map(0xA0000, second, kRead | kWrite | kGraphics);
  CHECK(findMatches(memory, "48 8B ?? 05 1?", options).size() == 4);
  options.filter.graphics = true;
  CHECK((findMatches(memory, "48 8B ?? 05 1?", options) ==
         std::vector<Address>{0xA0000 + kPage - 5}));
  options.filter = {};
  options.filter.exclude = [](const Region &region) { return region.name == "libc.prx"; };
  CHECK(findMatches(memory, "48 8B ?? 05 1?", options).size() == 3);
  memory.unmap(0xA0000);
  options.filter = {};
  options.filter.start = 0x10001;
  options.filter.end = secondBase + 1;
  CHECK((findMatches(memory, "48 8B ?? 05 1?", options) ==
         std::vector<Address>{0x10000 + kPage - 2}));

  FakeMemory runs;
  runs.map(0x5000, std::vector<uint8_t>(2 * kPage + 7, 0xAA));
  const std::vector<Address> overlapping = findMatches(runs, "AA AA AA");
  CHECK(overlapping.size() == 2 * kPage + 5 && overlapping[1] == 0x5001);
  CHECK(std::adjacent_find(overlapping.begin(), overlapping.end(),
                           [](Address x, Address y) { return y != x + 1; }) == overlapping.end());
  CHECK(findMatches(runs, "AA").size() == 2 * kPage + 7);

  SearchOptions capped;
  capped.max_hits = 10;
  capped.chunk_size = kPage;
  SearchControl control;
  const SearchResult cut = search_pattern(runs, makePattern("AA AA"), capped, control);
  CHECK(cut.truncated && !cut.cancelled && cut.hits.size() == 10 && control.hits == 10);

  SearchControl full;
  const SearchResult all = search_pattern(runs, makePattern("AA AA"), {}, full);
  CHECK(!all.truncated && !all.cancelled && full.progress == 1.0f);
  CHECK(!search_pattern(runs, BytePattern{}, {}, full).error.empty());
}

void testHolesAndCancel() {
  HoleyMemory memory;
  memory.bytes.assign(8 * kPage, 0);
  memory.holes = {memory.start + 2 * kPage, memory.start + 5 * kPage};
  memory.put(100, {1, 2, 3, 4});
  memory.put(2 * kPage - 2, {1, 2, 3, 4});
  memory.put(3 * kPage, {3, 4});
  memory.put(3 * kPage + 9, {1, 2, 3, 4});
  memory.put(5 * kPage + 50, {1, 2, 3, 4});
  memory.put(8 * kPage - 4, {1, 2, 3, 4});
  for (size_t chunk : {kPage, 4 * kPage, size_t{4} << 20}) {
    SearchOptions options;
    options.chunk_size = chunk;
    SearchControl control;
    const SearchResult result = search_pattern(memory, makePattern("01 02 03 04"), options, control);
    CHECK((result.hits == std::vector<Address>{memory.start + 100, memory.start + 3 * kPage + 9,
                                               memory.start + 8 * kPage - 4}));
    CHECK(!result.cancelled && control.progress == 1.0f);
  }

  SearchControl control;
  control.cancel = true;
  SearchResult result = search_pattern(memory, makePattern("00"), {}, control);
  CHECK(result.cancelled && result.hits.empty());

  SearchControl later;
  memory.holes.clear();
  memory.cancelControl = &later;
  memory.cancelAfter = 3;
  SearchOptions options;
  options.chunk_size = kPage;
  result = search_pattern(memory, makePattern("00"), options, later);
  CHECK(result.cancelled && !result.truncated && !result.hits.empty());
  CHECK(result.hits.back() < memory.start + 4 * kPage && later.progress == 0.5f);

  struct DeadMemory final : MemoryAccess {
    bool read(Address, void *, size_t) override { return false; }
    bool write(Address, const void *, size_t) override { return false; }
    std::vector<Region> regions() override { return {{0x1000, 0x1000 + 40 * kPage, kRead, ""}}; }
  } dead;
  SearchControl none;
  CHECK(search_pattern(dead, makePattern("01"), {}, none).hits.empty() &&
        none.progress == 1.0f);
}

void benchmark() {
  const size_t size = 64u << 20;
  std::vector<uint8_t> bytes(size);
  uint64_t x = 88172645463325252ull;
  for (size_t i = 0; i < size; i += 8) {
    x ^= x << 13, x ^= x >> 7, x ^= x << 17;
    std::memcpy(bytes.data() + i, &x, 8);
  }
  const uint8_t planted[] = {0x48, 0x8B, 0x33, 0x05, 0x17, 0xC3, 0x90, 0x90};
  std::memcpy(bytes.data() + size - 8, planted, 8);
  FakeMemory memory;
  memory.map(0x200000000, std::move(bytes));
  SearchControl control;
  const auto begin = std::chrono::steady_clock::now();
  const SearchResult result =
      search_pattern(memory, makePattern("48 8B ?? 05 1? C3 90 90"), {}, control);
  const double ms =
      std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - begin).count();
  CHECK(!result.hits.empty() && result.hits.back() == 0x200000000 + size - 8);
  std::printf("benchmark: pattern \"48 8B ?? 05 1? C3 90 90\" over 64 MB random: %.1f ms, %.0f MB/s "
              "(sanitizer build, reads included)\n",
              ms, 64000.0 / ms);
}

}

TEST_MAIN({
  testParse();
  testMatching();
  testHolesAndCancel();
  benchmark();
})
