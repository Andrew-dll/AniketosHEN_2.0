#include "access/access.hpp"
#include "access/access_logic.hpp"

#include <aniketos/proc_dmap.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <mutex>
#include <optional>
#include <sys/sysctl.h>
#include <sys/time.h>
#include <sys/types.h>
#include <sys/user.h>
#include <utility>
#include <vector>

#include <ps5/kernel.h>
#include <ps5/mdbg.h>

extern "C" int sceKernelGetAppInfo(pid_t pid, void *app_info);

namespace memdbg {
namespace {

static_assert(offsetof(kinfo_vmentry, kve_start) == kVmentryStart);
static_assert(offsetof(kinfo_vmentry, kve_end) == kVmentryEnd);
static_assert(offsetof(kinfo_vmentry, kve_protection) == kVmentryProtection);
static_assert(offsetof(kinfo_vmentry, kve_path) == kVmentryPath);

constexpr int kMaxMapEntries = 1 << 14;
constexpr size_t kMaxRunBytes = 64u << 10;
constexpr size_t kBulkThreshold = 16u << 10;
constexpr int kMdbgStrikes = 3;
constexpr int kFreshMs = 20;
constexpr int kMapCacheMs = 1000;
constexpr int kMaxMapReadAttempts = 3;
constexpr int kMaxNamelessCalls = 3;
constexpr Address kUserAddressLimit = 0x0000800000000000ull;

constexpr bool user_range_ok(Address address, size_t size) {
  return range_ok(address, size) && address < kUserAddressLimit &&
         size <= kUserAddressLimit - address;
}

bool sysctl_proc(int what, int pid, std::vector<uint8_t> &out) {
  int mib[4] = {CTL_KERN, KERN_PROC, what, pid};
  size_t size = 0;
  if (sysctl(mib, 4, nullptr, &size, nullptr, 0) != 0 || size == 0) return false;
  size += size / 4 + 0x4000;
  out.resize(size);
  if (sysctl(mib, 4, out.data(), &size, nullptr, 0) != 0) return false;
  out.resize(size);
  return true;
}

bool process_start(int pid, timeval *start) {
  alignas(kinfo_proc) uint8_t buffer[4096];
  size_t size = sizeof(buffer);
  int mib[4] = {CTL_KERN, KERN_PROC, KERN_PROC_PID, pid};
  if (sysctl(mib, 4, buffer, &size, nullptr, 0) != 0 ||
      size < offsetof(kinfo_proc, ki_start) + sizeof(timeval))
    return false;
  std::memcpy(start, buffer + offsetof(kinfo_proc, ki_start), sizeof(*start));
  return true;
}

struct PageReader {
  const aniketos_proc_dmap_ctx *context;

  bool operator()(uint64_t phys, void *to, size_t size) const {
    return aniketos_proc_copyout_phys(context, phys, to, size) == 0;
  }
};

class ConsoleAccess final : public MemoryAccess {
public:
  ConsoleAccess(int pid, timeval start, Backend backend, aniketos_proc_dmap_ctx context,
                std::shared_ptr<std::mutex> kernel)
      : pid_(pid), start_(start), backend_(backend), context_(context), kernel_(std::move(kernel)),
        page_walker_(context_.cr3, PageReader{&context_}) {}

  bool read(Address address, void *out, size_t size) override {
    if (!out || !user_range_ok(address, size)) return false;
    if (backend_ == Backend::Mdbg && !is_mapped(address, size, kRead)) return false;
    std::lock_guard<std::mutex> lock(*kernel_);
    if (backend_ == Backend::Mdbg)
      return same_process() &&
             mdbg_copyout(pid_, static_cast<intptr_t>(address), out, size) >= 0;
    const auto now = std::chrono::steady_clock::now();
    if (now - fresh_walk_time_ > std::chrono::milliseconds(kFreshMs)) {
      if (!same_process()) return false;
      page_walker_.forget();
      fresh_walk_time_ = now;
    }
    if (!plan_runs(address, size, kMaxRunBytes,
                   [this](Address va, uint64_t *phys, uint64_t *limit) {
                     return page_walker_.translate(va, phys, limit);
                   },
                   planned_runs_))
      return false;
    auto *to = static_cast<uint8_t *>(out);
    if (size >= kBulkThreshold && mdbg_strikes_ < kMdbgStrikes) {
      const size_t probe = std::min<size_t>(planned_runs_[0].size, 0x1000);
      const auto probe_start = std::chrono::steady_clock::now();
      if (aniketos_proc_copyout_phys(&context_, planned_runs_[0].phys, to, probe) != 0)
        return false;
      const auto probe_time = std::chrono::duration_cast<std::chrono::microseconds>(
          std::chrono::steady_clock::now() - probe_start);
      planned_runs_[0].phys += probe;
      planned_runs_[0].size -= probe;
      to += probe;
      if (copy_is_slow(static_cast<uint64_t>(probe_time.count()), probe)) {
        const size_t remaining = size - probe;
        place_marks(to, remaining);
        if (mdbg_copyout(pid_, static_cast<intptr_t>(address + probe), to, remaining) >= 0 &&
            marks_gone(to, remaining)) {
          mdbg_strikes_ = 0;
          return true;
        }
        ++mdbg_strikes_;
      }
    }
    for (const PhysRun &run : planned_runs_) {
      if (run.size && aniketos_proc_copyout_phys(&context_, run.phys, to, run.size) != 0)
        return false;
      to += run.size;
    }
    return true;
  }

  bool write(Address address, const void *data, size_t size) override {
    if (!data || !user_range_ok(address, size)) return false;
    if (backend_ == Backend::Mdbg && !is_mapped(address, size, 0)) return false;
    std::lock_guard<std::mutex> lock(*kernel_);
    if (!same_process()) return false;
    if (backend_ == Backend::Mdbg)
      return mdbg_copyin(pid_, data, static_cast<intptr_t>(address), size) >= 0;
    const auto translate = [this](Address va, uint64_t *phys, uint64_t *limit) {
      return aniketos_proc_translate(&context_, va, phys, limit) == 0;
    };
    if (!copy_by_pages(address, nullptr, size, translate,
                       [](uint64_t, uint8_t *, size_t) { return true; }))
      return false;
    return aniketos_proc_copyin(pid_, address, data, size) == 0;
  }

  std::vector<Region> regions() override {
    std::vector<uint64_t> offsets;
    std::vector<Region> map;
    std::vector<Region> kernel;
    for (int attempt = 0;; ++attempt) {
      offsets.clear();
      map = sysctl_map(&offsets);
      const auto by_start = [](const Region &a, const Region &b) { return a.start < b.start; };
      if (!std::is_sorted(map.begin(), map.end(), by_start)) {
        std::sort(map.begin(), map.end(), by_start);
        offsets.clear();
      }
      kernel = kernel_map(map);
      if (!plausible_map(kernel)) kernel.clear();
      if (map.empty()) break;
      const bool named = names_agree(map, kernel);
      if (named) apply_names(map, kernel);
      if (named || attempt + 1 >= kMaxMapReadAttempts ||
          nameless_call_streak_.load() >= kMaxNamelessCalls) {
        if (named)
          nameless_call_streak_.store(0);
        else
          nameless_call_streak_.fetch_add(1);
        break;
      }
    }
    if (map.empty()) map = std::move(kernel);
    if (backend_ == Backend::Dmap) mark_graphics(map, offsets);
    return normalize_regions(std::move(map));
  }

private:
  bool same_process() const {
    timeval now{};
    return process_start(pid_, &now) && now.tv_sec == start_.tv_sec &&
           now.tv_usec == start_.tv_usec;
  }

  std::vector<Region> sysctl_map(std::vector<uint64_t> *offsets = nullptr) {
    std::vector<uint8_t> buffer;
    if (!sysctl_proc(KERN_PROC_VMMAP, pid_, buffer)) return {};
    return parse_vmmap(buffer.data(), buffer.size(), offsets);
  }

  void mark_graphics(std::vector<Region> &map, const std::vector<uint64_t> &offsets) {
    std::lock_guard<std::mutex> lock(*kernel_);
    if (!same_process()) return;
    PageWalker walker(context_.cr3, PageReader{&context_});
    graphics_.mark(map, offsets, [&walker](Address va) {
      uint64_t phys = 0;
      uint64_t limit = 0;
      return walker.translate(va, &phys, &limit) ? walker.last_entry() : uint64_t{0};
    });
  }

  bool is_mapped(Address address, size_t size, uint32_t needed) {
    std::lock_guard<std::mutex> lock(map_mutex_);
    const auto now = std::chrono::steady_clock::now();
    if (cached_map_.empty() ||
        now - cached_map_time_ > std::chrono::milliseconds(kMapCacheMs)) {
      cached_map_ = normalize_regions(sysctl_map());
      cached_map_time_ = now;
    }
    return covered(cached_map_, address, size, needed);
  }

  std::vector<Region> kernel_map(const std::vector<Region> &map) {
    std::lock_guard<std::mutex> lock(*kernel_);
    uint64_t header = 0;
    const intptr_t proc = same_process() ? kernel_get_proc(pid_) : 0;
    if (!proc || kernel_copyout(proc + KERNEL_OFFSET_PROC_P_VMSPACE, &header, sizeof(header)) != 0 ||
        !kernel_pointer_ok(header))
      return {};
    std::optional<MapEntryLayout> layout = known_layout();
    if (!layout) {
      std::vector<uint64_t> addresses;
      std::vector<std::vector<uint8_t>> records;
      const bool addresses_read =
          walk(header, kMapEntryFirstFree, [&](uint64_t at, const std::vector<uint8_t> &) {
            addresses.push_back(at);
          });
      const size_t entry_size = addresses_read ? map_entry_size(std::move(addresses)) : 0;
      if (!entry_size ||
          !walk(header, entry_size, [&](uint64_t, const std::vector<uint8_t> &record) {
            records.push_back(record);
          }) ||
          !(layout = detect_map_entry_layout(records, map)))
        return {};
      known_layout(layout);
    }
    std::vector<Region> out;
    if (!walk(header, layout->bytes(), [&](uint64_t, const std::vector<uint8_t> &record) {
          out.push_back(parse_map_entry(record.data(), *layout).region);
        }))
      return {};
    return out;
  }

  template <class Each>
  static bool walk(uint64_t header, size_t bytes, Each &&each) {
    std::vector<uint8_t> record(bytes);
    if (kernel_copyout(static_cast<intptr_t>(header), record.data(), bytes) != 0) return false;
    uint64_t at = access_detail::load<uint64_t>(record.data() + kMapEntryNext);
    for (int count = 0; at != header; ++count) {
      if (count >= kMaxMapEntries || !kernel_pointer_ok(at) ||
          kernel_copyout(static_cast<intptr_t>(at), record.data(), bytes) != 0)
        return false;
      each(at, record);
      at = access_detail::load<uint64_t>(record.data() + kMapEntryNext);
    }
    return true;
  }

  static std::optional<MapEntryLayout> known_layout(
      std::optional<MapEntryLayout> found = std::nullopt) {
    static std::mutex mutex;
    static std::optional<MapEntryLayout> layout;
    std::lock_guard<std::mutex> lock(mutex);
    if (found) layout = found;
    return layout;
  }

  const int pid_;
  const timeval start_;
  const Backend backend_;
  const aniketos_proc_dmap_ctx context_;
  const std::shared_ptr<std::mutex> kernel_;
  PageWalker<PageReader> page_walker_;
  std::chrono::steady_clock::time_point fresh_walk_time_{};
  std::vector<PhysRun> planned_runs_;
  int mdbg_strikes_ = 0;
  GraphicsMarks graphics_;
  std::mutex map_mutex_;
  std::vector<Region> cached_map_;
  std::chrono::steady_clock::time_point cached_map_time_;
  std::atomic<int> nameless_call_streak_{0};
};

class Processes final : public ProcessSource {
public:
  std::vector<ProcessInfo> list() override {
    std::vector<ProcessInfo> result;
    std::vector<uint8_t> table;
    if (!sysctl_proc(KERN_PROC_PROC, 0, table)) return result;
    for (size_t offset = 0; table.size() - offset >= sizeof(kinfo_proc);) {
      kinfo_proc record;
      std::memcpy(&record, table.data() + offset, sizeof(record));
      if (record.ki_structsize <= 0 ||
          static_cast<size_t>(record.ki_structsize) > table.size() - offset)
        break;
      offset += static_cast<size_t>(record.ki_structsize);
      ProcessInfo info;
      info.pid = record.ki_pid;
      info.name.assign(record.ki_comm, strnlen(record.ki_comm, sizeof(record.ki_comm)));
      uint8_t app_info[kAppInfoBytes] = {};
      if (sceKernelGetAppInfo(record.ki_pid, app_info) == 0)
        info.title_id = title_id_from_app_info(app_info);
      if (!is_game(info)) continue;
      result.push_back(std::move(info));
    }
    return result;
  }

  std::unique_ptr<MemoryAccess> open(int pid) override {
    timeval start{};
    if (pid <= 0 || !process_start(pid, &start)) return nullptr;
    uint8_t app_info[kAppInfoBytes] = {};
    if (sceKernelGetAppInfo(pid, app_info) != 0) return nullptr;
    if (!is_game_title(title_id_from_app_info(app_info))) return nullptr;
    const Backend backend = backend_for_firmware(kernel_get_fw_version());
    aniketos_proc_dmap_ctx context{};
    if (backend == Backend::Dmap) {
      std::lock_guard<std::mutex> lock(*kernel_);
      if (aniketos_proc_dmap_init(pid, &context) != 0) return nullptr;
    }
    return std::unique_ptr<MemoryAccess>(
        new ConsoleAccess(pid, start, backend, context, kernel_));
  }

private:
  const std::shared_ptr<std::mutex> kernel_ = std::make_shared<std::mutex>();
};

}

std::unique_ptr<ProcessSource> make_console_process_source() {
  return std::make_unique<Processes>();
}

}
