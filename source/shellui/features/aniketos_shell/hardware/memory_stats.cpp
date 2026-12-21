#include "aniketos_shell/hardware/memory_stats.hpp"

#include "x5guard/diag.hpp"

#include <array>
#include <cstdint>
#include <mutex>
#include <string>
#include <sys/types.h>
#include <sys/sysctl.h>

extern "C" int get_page_table_stats(int vm, int type, int *total_mb,
                                    int *free_mb);

namespace AniketosShell::Memory {
namespace {

constexpr int kFirstVm = 0;
constexpr int kLastVm = 3;
constexpr int kCpuPoolType = 1;
constexpr int kGpuPoolType = 2;
constexpr uint64_t kMegabyte = 1024u * 1024u;
constexpr uint64_t kMinimumPhysicalMb = 1024;
constexpr uint64_t kMaximumPhysicalMb = 131072;

using PoolList = std::array<Stats, kLastVm - kFirstVm + 1>;

bool is_valid_usage(int total_mb, int free_mb) {
  return total_mb > 0 && free_mb >= 0 && free_mb <= total_mb;
}

Stats query_pool(int vm, int type) {
  int total_mb = 0;
  int free_mb = 0;
  if (get_page_table_stats(vm, type, &total_mb, &free_mb) != 0 ||
      !is_valid_usage(total_mb, free_mb))
    return {};
  Stats result{};
  result.valid = true;
  result.total_mb = total_mb;
  result.free_mb = free_mb;
  result.used_mb = total_mb - free_mb;
  return result;
}

bool is_better_system_candidate(const Stats &candidate, bool candidate_is_pair,
                                const Stats &current, bool current_is_pair) {
  if (!candidate.valid)
    return false;
  if (!current.valid)
    return true;
  if (candidate.total_mb != current.total_mb)
    return candidate.total_mb > current.total_mb;
  return candidate_is_pair && !current_is_pair;
}

bool read_unsigned_sysctl(const char *name, uint64_t &out) {
  out = 0;
  size_t size = sizeof(out);
  if (sysctlbyname(name, &out, &size, nullptr, 0) != 0 || size == 0 ||
      size > sizeof(out))
    return false;
  return true;
}

bool read_physical_system(Stats &out) {
  out = {};
  static std::mutex cache_mutex;
  static bool probed = false;
  static uint64_t total_mb = 0;
  static uint64_t page_size = 0;
  std::lock_guard<std::mutex> lock(cache_mutex);
  if (!probed) {
    probed = true;
    uint64_t physical_bytes = 0;
    if (read_unsigned_sysctl("hw.physmem", physical_bytes) &&
        read_unsigned_sysctl("hw.pagesize", page_size) && page_size != 0) {
      const uint64_t physical_mb = physical_bytes / kMegabyte;
      if (physical_mb >= kMinimumPhysicalMb &&
          physical_mb <= kMaximumPhysicalMb)
        total_mb = physical_mb;
    }
  }

  uint64_t free_pages = 0;
  if (total_mb == 0 ||
      !read_unsigned_sysctl("vm.stats.vm.v_free_count", free_pages) ||
      free_pages > UINT64_MAX / page_size ||
      (free_pages * page_size) / kMegabyte > total_mb) {
    total_mb = 0;
    return false;
  }

  out.valid = true;
  out.whole_system_memory = true;
  out.total_mb = static_cast<int>(total_mb);
  out.free_mb = static_cast<int>((free_pages * page_size) / kMegabyte);
  out.used_mb = out.total_mb - out.free_mb;
  return true;
}

bool read_page_table_pools(Stats &out) {
  PoolList cpu{};
  PoolList gpu{};
  for (int vm = kFirstVm; vm <= kLastVm; ++vm) {
    const auto index = static_cast<size_t>(vm - kFirstVm);
    cpu[index] = query_pool(vm, kCpuPoolType);
    gpu[index] = query_pool(vm, kGpuPoolType);
  }

  bool best_is_pair = false;
  for (size_t index = 0; index < cpu.size(); ++index) {
    if (!cpu[index].valid || !gpu[index].valid)
      continue;
    Stats candidate{};
    candidate.valid = true;
    candidate.whole_system_memory = true;
    candidate.total_mb = cpu[index].total_mb + gpu[index].total_mb;
    candidate.free_mb = cpu[index].free_mb + gpu[index].free_mb;
    candidate.used_mb = candidate.total_mb - candidate.free_mb;
    if (is_better_system_candidate(candidate, true, out, best_is_pair)) {
      out = candidate;
      best_is_pair = true;
    }
  }

  const auto consider_single_pools = [&](const PoolList &pools) {
    for (const Stats &candidate : pools) {
      if (is_better_system_candidate(candidate, false, out, best_is_pair)) {
        out = candidate;
        best_is_pair = false;
      }
    }
  };
  consider_single_pools(cpu);
  if (!out.valid)
    consider_single_pools(gpu);
  return out.valid;
}

void note_source(const char *source) {
  static std::once_flag once;
  std::call_once(once, [source] {
    namespace Diag = X5Guard::Diag;
    const std::string detail =
        source ? std::string("using ") + source
               : std::string("page-table pools vm 0..3 invalid, "
                             "hw.physmem/vm.stats.vm.v_free_count rejected");
    Diag::Note(Diag::Kind::Other, "memory source", source != nullptr, detail,
               "MemoryStats");
    if (!source)
      Diag::FeatureOff("MemoryStats",
                       "no page-table pool nor sysctl memory figures passed "
                       "the sanity checks");
  });
}

}

bool ReadSystem(Stats &out) {
  out = {};
  Stats pools{};
  const bool pools_valid = read_page_table_pools(pools);
  if (pools_valid && pools.whole_system_memory) {
    note_source("page-table pools");
    out = pools;
    return true;
  }
  if (read_physical_system(out)) {
    note_source("sysctl hw.physmem");
    return true;
  }
  note_source(pools_valid ? "a single page-table pool" : nullptr);
  if (pools_valid) {
    out = pools;
    return true;
  }
  return false;
}

}
