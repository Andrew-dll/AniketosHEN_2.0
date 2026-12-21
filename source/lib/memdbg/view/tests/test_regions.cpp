#include "memdbg/test.hpp"
#include "view/view.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

using namespace memdbg;

static std::vector<Region> make_game_map() {
  const uint32_t rx = kRead | kExecute;
  const uint32_t ro = kRead;
  const uint32_t rw = kRead | kWrite;
  std::vector<Region> map;
  Address at = 0x400000;
  auto add_region = [&](uint64_t size, uint32_t protection, const char *name) {
    map.push_back({at, at + size, protection, name});
    at += size + 0x4000;
  };
  add_region(0x2000000, rx, "executable");
  add_region(0x800000, ro, "executable");
  add_region(0x400000, rw, "executable");
  add_region(0x1000000, rw, "executable");
  at = 0x800000000;
  for (const char *name : {"libkernel.sprx", "libSceLibcInternal.sprx", "libc.prx", "libSceFios2.prx",
                           "libSceGnmDriver.sprx", "libSceAgc.sprx", "libScePad.sprx", "libSceAudioOut.sprx",
                           "libSceNet.sprx", "libSceVideoOut.sprx", "libfmod.prx", "/app0/sce_module/libPhysX.PRX"}) {
    add_region(0x100000, rx, name);
    add_region(0x40000, ro, name);
    add_region(0x20000, rw, name);
  }
  at = 0x200000000;
  for (int i = 0; i < 40; i++) add_region(0x200000, rw, i % 4 ? "anon:000819401c98" : "");
  add_region(0x40000000, rw, "anon:GameHeap");
  add_region(0x10000, rw | kExecute, "anon:jit");
  add_region(0x100000, 0, "anon:guard");
  at = 0x7ef000000;
  add_region(0x200000, rw, "main stack");
  add_region(0x10000, rw, "SceAudioThread Stack");
  at = 0x1000000000;
  add_region(0x80000000, rw, "SceGnmDriver");
  add_region(0x100000000, rw | kGraphics, "GPU shared vram");
  add_region(0x10000000, rw | kGraphics, "");
  add_region(0x100000, rw, "SceLibcHeap");
  add_region(0x10000000, rw, "SceVideoOutFrameBuffer");
  add_region(0x1000000, ro, "/app0/data.pak");
  add_region(0x200000, rw, "SceNpTrophy");
  add_region(0x400000000, rw, "anon:reserve");
  std::sort(map.begin(), map.end(), [](const Region &a, const Region &b) { return a.start < b.start; });
  return map;
}

static uint64_t sum_region_bytes(const std::vector<Region> &regions) {
  uint64_t total = 0;
  for (const Region &region : regions) total += region.end - region.start;
  return total;
}

static bool has_region(const std::vector<Region> &regions, const char *name) {
  for (const Region &region : regions)
    if (region.name == name) return true;
  return false;
}

static void test_modules() {
  const std::vector<Region> sample = {
      {0x400000, 0x500000, kRead | kExecute, "executable"},
      {0x500000, 0x520000, kRead, "executable"},
      {0x600000, 0x640000, kRead | kWrite | kGraphics, "executable"},
      {0x700000, 0x710000, kRead | kWrite, "SceLibcHeap"},
      {0x800000, 0x810000, kRead | kExecute, "libc.prx"},
      {0x810000, 0x820000, kRead | kWrite, "anon:between"},
      {0x820000, 0x830000, kRead | kWrite, "libc.prx"},
      {0x900000, 0x910000, kRead | kWrite, "MainThread"},
      {0xa00000, 0xa00000, kRead, "libempty.sprx"}};
  const ModuleMap modules = map_modules(sample);
  CHECK(modules.modules.size() == 2 && modules.pieces.size() == 5);
  const Module &exe = modules.modules[0];
  const Module &libc = modules.modules[1];
  CHECK(exe.name == "executable" && exe.kind == RegionKind::Executable && exe.base == 0x400000 &&
        exe.end == 0x640000 && exe.size == 0x160000 && exe.regions == 3 &&
        exe.protection == (kRead | kWrite | kExecute));
  CHECK(libc.name == "libc.prx" && libc.kind == RegionKind::Library && libc.base == 0x800000 &&
        libc.end == 0x830000 && libc.size == 0x20000 && libc.regions == 2);
  CHECK(module_relative(modules, 0x400000) == "executable+0x0" &&
        module_relative(modules, 0x63ffff) == "executable+0x23ffff");
  CHECK(module_relative(modules, 0x820008) == "libc.prx+0x20008");
  for (const Address address : {Address{0x520000}, Address{0x810000}, Address{0x81ffff}, Address{0x3fffff},
                                Address{0x830000}, Address{0x700010}, Address{0x900010}, Address{0}, ~Address{0}})
    CHECK(module_relative(modules, address).empty() && !module_at(modules, address));
  CHECK(find_module(modules, "libc.prx") == &libc && find_module(modules, "eboot") == &exe &&
        find_module(modules, "eboot.bin") == &exe && !find_module(modules, "libc") &&
        !find_module(modules, ""));
  const ModuleMap empty = map_modules({});
  CHECK(empty.modules.empty() && module_relative(empty, 0x1000).empty());
}

TEST_MAIN({
  const std::vector<Region> map = make_game_map();
  const RegionSummary summary = summarize_regions(map);

  CHECK(summary.groups.size() == 16);
  const RegionGroup &exe = summary.groups[0];
  CHECK(exe.kind == RegionKind::Executable && exe.name == "executable" && exe.members.size() == 4);
  CHECK(exe.start == 0x400000 && exe.size == 0x2000000 + 0x800000 + 0x400000 + 0x1000000);
  CHECK(exe.end == map[3].end && exe.protection == (kRead | kWrite | kExecute));

  size_t library_count = 0;
  Address last_start = 0;
  for (const RegionGroup &group : summary.groups) {
    if (group.kind != RegionKind::Library) continue;
    library_count++;
    CHECK(group.members.size() == 3 && group.size == 0x160000 && group.start > last_start);
    last_start = group.start;
  }
  CHECK(library_count == 12 && summary.groups[1].name == "libkernel.sprx" &&
        summary.groups[12].name == "libphysx.prx");

  const RegionGroup &heap = summary.groups[13];
  CHECK(heap.kind == RegionKind::Heap && heap.name == "anonymous" && heap.members.size() == 45);
  const RegionGroup &stacks = summary.groups[14];
  CHECK(stacks.kind == RegionKind::Stack && stacks.members.size() == 2 && stacks.size == 0x210000);
  const RegionGroup &other = summary.groups[15];
  CHECK(other.kind == RegionKind::Other && other.members.size() == 6);

  size_t member_count = 0;
  uint64_t summed_bytes = 0;
  for (const RegionGroup &group : summary.groups) {
    member_count += group.members.size();
    summed_bytes += group.size;
    for (uint32_t index : group.members) CHECK(region_kind(map[index]) == group.kind);
  }
  CHECK(member_count == map.size() && summed_bytes == summary.total_bytes &&
        summary.total_bytes == sum_region_bytes(map));
  CHECK(summary.readable_bytes == summary.total_bytes - 0x100000);
  CHECK(summary.writable_bytes == sum_region_bytes(preset_regions(map, ScanPreset::Writable)) + 0x110000000);
  CHECK(summarize_regions({}).groups.empty());

  const std::vector<Region> game_data = preset_regions(map, ScanPreset::GameData);
  CHECK(has_region(game_data, "executable") && has_region(game_data, "libc.prx") &&
        has_region(game_data, "anon:GameHeap") && has_region(game_data, "") &&
        has_region(game_data, "anon:000819401c98") && has_region(game_data, "main stack") &&
        has_region(game_data, "SceLibcHeap") && has_region(game_data, "anon:reserve"));
  CHECK(has_region(game_data, "libSceGnmDriver.sprx"));
  CHECK(!has_region(game_data, "SceGnmDriver") && !has_region(game_data, "GPU shared vram") &&
        !has_region(game_data, "SceVideoOutFrameBuffer") && !has_region(game_data, "SceNpTrophy") &&
        !has_region(game_data, "SceAudioThread Stack"));
  CHECK(!has_region(game_data, "anon:jit") && !has_region(game_data, "anon:guard") &&
        !has_region(game_data, "/app0/data.pak"));
  for (const Region &region : game_data)
    CHECK((region.protection & (kRead | kWrite | kExecute | kGraphics)) == (kRead | kWrite));
  CHECK(game_data.size() == 2 + 12 + 40 + 1 + 1 + 1 + 1);

  const std::vector<Region> writable = preset_regions(map, ScanPreset::Writable);
  CHECK(has_region(writable, "anon:jit") && has_region(writable, "SceGnmDriver") &&
        !has_region(writable, "anon:guard") && !has_region(writable, "GPU shared vram") &&
        writable.size() == game_data.size() + 5);
  const std::vector<Region> code = preset_regions(map, ScanPreset::Code);
  CHECK(code.size() == 1 + 12 + 1 && has_region(code, "anon:jit"));
  CHECK(preset_regions(map, ScanPreset::Readable).size() == map.size() - 1);
  CHECK(!in_preset({0x1000, 0x2000, kWrite, ""}, ScanPreset::Writable));

  for (const char *name : {"stack guard", "SceGnmCwsr", "SceAgcDdid", "SceKernelInternalMemory",
                           "/SceAuOut2SysShm0x147", "SceNpLookup", "SceVideoOutServiceThread"})
    CHECK(is_system_region({0x1000, 0x2000, kRead | kWrite, name}));
  for (const char *name : {"", "anon:00000057a7f8", "SceLibcHeap", "SceNpGlobalHeap", "SceSaveDataHeap",
                           "SceKernelPrimaryTcbTls", "sceVoiceUpdate", "[RAGE] RenderThread", "executable",
                           "libSceNet.sprx", "/"})
    CHECK(!is_system_region({0x1000, 0x2000, kRead | kWrite, name}));

  CHECK(describe_address(map, 0x400000 + 0x2000000 + 0x4000 + 0x10) == "executable+0x2004010");

  test_modules();
})
