#include "memdbg/fake_memory.hpp"
#include "memdbg/test.hpp"
#include "search/search.hpp"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string_view>
#include <vector>

using namespace memdbg;

namespace {

constexpr size_t kPage = 16 * 1024;
constexpr Address kExe = 0x400000;
constexpr Address kExeData = 0x410000;
constexpr Address kLib = 0x800000;
constexpr Address kHeap = 0x20000000;
constexpr Address kTarget = kHeap + 0x3000 + 0x48;

void write_pointer(std::vector<uint8_t> &bytes, size_t offset, Address value) {
  std::memcpy(bytes.data() + offset, &value, sizeof(value));
}

void build_fixture(FakeMemory &memory) {
  std::vector<uint8_t> text(kPage, 0x90);
  std::vector<uint8_t> data(kPage, 0);
  std::vector<uint8_t> lib(kPage, 0);
  std::vector<uint8_t> heap(4 * kPage, 0);
  write_pointer(data, 0x120, kHeap + 0x1000);
  write_pointer(heap, 0x1018, kHeap + 0x2000);
  write_pointer(heap, 0x2080, kHeap + 0x3000);
  write_pointer(lib, 0x40, kHeap + 0x3000);
  write_pointer(heap, 0x5000, kTarget);
  write_pointer(heap, 0x5008, kTarget + 8);
  write_pointer(heap, 0x5010, kTarget - 0x1001);
  write_pointer(heap, 0x5019, kTarget);
  write_pointer(heap, 4 * kPage - 8, kTarget - 0x1000);
  memory.map(kExe, text, kRead | kExecute, "executable");
  memory.map(kExeData, data, kRead | kWrite, "executable");
  memory.map(kLib, lib, kRead | kWrite, "libgame.prx");
  memory.map(kHeap, heap, kRead | kWrite, "anon:heap");
}

bool contains_path(FakeMemory &memory, const PointerPathResult &result, std::string_view module,
                   uint64_t offset, const std::vector<uint32_t> &offsets) {
  for (const PointerChain &path : result.paths) {
    Address resolved = 0;
    CHECK(resolve_pointer_path(memory, result.modules[path.module].name, path.module_offset,
                               path.offsets, path.depth, resolved) &&
          resolved == kTarget);
    const std::vector<uint32_t> path_offsets(path.offsets, path.offsets + path.depth);
    if (result.modules[path.module].name == module && path.module_offset == offset &&
        path_offsets == offsets)
      return true;
  }
  return false;
}

void run() {
  FakeMemory memory;
  build_fixture(memory);
  SearchOptions options;
  options.chunk_size = kPage;

  SearchControl control;
  PointerResult result = search_pointers(memory, kTarget, 0x1000, options, control);
  CHECK(result.hits.size() == 4 && !result.truncated && control.hits == 4 &&
        control.progress == 1.0f);
  CHECK(result.hits[0].slot == kLib + 0x40 && result.hits[0].offset == 0x48);
  CHECK(result.hits[1].slot == kHeap + 0x2080 && result.hits[1].offset == 0x48);
  CHECK(result.hits[2].slot == kHeap + 0x5000 && result.hits[2].offset == 0);
  CHECK(result.hits[3].slot == kHeap + 4 * kPage - 8 && result.hits[3].offset == 0x1000);
  CHECK(search_pointers(memory, kTarget, 0, options, control).hits.size() == 1);
  options.max_hits = 2;
  result = search_pointers(memory, kTarget, 0x1000, options, control);
  CHECK(result.truncated && !result.cancelled && result.hits.size() == 2);
  options.max_hits = 100;
  options.filter.name_contains = "lib";
  CHECK(search_pointers(memory, kTarget, 0x1000, options, control).hits.size() == 1);
  options.filter = {};
  options.filter.start = kHeap + 0x2081;
  options.filter.end = kHeap + 0x5007;
  CHECK(search_pointers(memory, kTarget, 0x1000, options, control).hits.empty());

  PointerPathOptions path_options;
  path_options.chunk_size = kPage;
  SearchControl path_control;
  PointerPathResult paths = search_pointer_paths(memory, kTarget, path_options, path_control);
  CHECK(!paths.truncated && !paths.cancelled && path_control.progress == 1.0f);
  CHECK(paths.paths.size() == 2 && path_control.hits == 2);
  CHECK(contains_path(memory, paths, "libgame.prx", 0x40, {0x48}));
  CHECK(contains_path(memory, paths, "executable", 0x10120, {0x18, 0x80, 0x48}));
  CHECK(paths.paths[0].depth == 1 && paths.modules[paths.paths[1].module].base == kExe);

  path_options.depth = 2;
  paths = search_pointer_paths(memory, kTarget, path_options, path_control);
  CHECK(paths.paths.size() == 1 && paths.paths[0].depth == 1);

  path_options.depth = 3;
  path_options.max_candidates_per_level = 1;
  paths = search_pointer_paths(memory, kTarget, path_options, path_control);
  CHECK(paths.truncated &&
        contains_path(memory, paths, "executable", 0x10120, {0x18, 0x80, 0x48}));
  path_options.max_candidates_per_level = 100000;
  path_options.max_paths = 1;
  paths = search_pointer_paths(memory, kTarget, path_options, path_control);
  CHECK(paths.truncated && !paths.cancelled && paths.paths.size() == 1);

  FakeMemory restarted;
  std::vector<uint8_t> data(kPage, 0);
  std::vector<uint8_t> heap(kPage, 0);
  write_pointer(data, 0x120, 0x7000100);
  write_pointer(heap, 0x118, 0x7000800);
  write_pointer(heap, 0x880, 0x7000900);
  restarted.map(0x900000, std::vector<uint8_t>(0x10000, 0x90), kRead | kExecute, "executable");
  restarted.map(0x910000, data, kRead | kWrite, "executable");
  restarted.map(0x7000000, heap, kRead | kWrite, "anon:heap");
  const uint32_t offsets[] = {0x18, 0x80, 0x48};
  Address resolved = 0;
  CHECK(resolve_pointer_path(restarted, "executable", 0x10120, offsets, 3, resolved) &&
        resolved == 0x7000948);
  CHECK(!resolve_pointer_path(restarted, "libgame.prx", 0x40, offsets, 1, resolved));
  CHECK(!resolve_pointer_path(restarted, "executable", 0x10128, offsets, 3, resolved));

  SearchControl cancelled_control;
  cancelled_control.cancel = true;
  paths = search_pointer_paths(memory, kTarget, PointerPathOptions{}, cancelled_control);
  CHECK(paths.cancelled && paths.paths.empty());
  CHECK(search_pointers(memory, kTarget, 8, SearchOptions{}, cancelled_control).cancelled);
  CHECK(is_static_region({0, 1, kRead, "libc.prx"}) && !is_static_region({0, 1, kRead, ""}) &&
        !is_static_region({0, 1, kRead, "anon:heap"}));
  CHECK(is_static_region({0, 1, kRead, "executable"}) &&
        is_static_region({0, 1, kRead, "libkernel.sprx"}) &&
        !is_static_region({0, 1, kRead, "SceLibcHeap"}) &&
        !is_static_region({0, 1, kRead, "MainThread"}) &&
        !is_static_region({0, 1, kRead, "stack guard"}));
  FakeMemory named_memory;
  build_fixture(named_memory);
  std::vector<uint8_t> libc_heap(kPage, 0);
  write_pointer(libc_heap, 0x10, kHeap + 0x3000);
  named_memory.map(0x900000, libc_heap, kRead | kWrite, "SceLibcHeap");
  SearchControl named_control;
  PointerPathOptions module_options;
  module_options.chunk_size = kPage;
  PointerPathResult module_paths =
      search_pointer_paths(named_memory, kTarget, module_options, named_control);
  CHECK(module_paths.paths.size() == 2 && module_paths.modules.size() == 2);
  for (const PointerModule &module : module_paths.modules)
    CHECK(module.name != "SceLibcHeap");
}

}

TEST_MAIN({ run(); })
