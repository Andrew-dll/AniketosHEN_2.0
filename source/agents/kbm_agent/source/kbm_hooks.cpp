#include "kbm_hooks.hpp"

#include <atomic>
#include <stddef.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#include <ps5/kernel.h>

#include <aniketos/ds4_bridge.hpp>
#include <aniketos/game_agent.hpp>

#include "kbm_input.hpp"

namespace aniketos::kbm::hooks {
namespace {

using namespace aniketos::game_agent;

constexpr struct {
  const char *name;
  const char *nid;
  uint32_t stride;
} kReadCalls[kKindCount] = {
    {"scePadReadState", "YndgXqQVV7c", 0x78},
    {"scePadRead", "q1cHNfGycLI", 0x78},
    {"scePadReadStateExt", "5Wf4q349s+Q", 0x80},
    {"scePadReadExt", "QjwkT2Ycmew", 0x80},
};

constexpr uint64_t kStaleHeartbeatUs = 200000;
constexpr uint64_t kRescanIntervalUs = 3000000;
constexpr uint64_t kHandleCheckIntervalUs = 1000000;
constexpr size_t kControlMapSize =
    (sizeof(ControlPage) + kPageSize - 1) & ~(kPageSize - 1);

ControlPage *s_control;
uint32_t s_agent_generation;
TickFn s_tick;
uint64_t s_real_reads[kKindCount];
uint64_t s_our_hooks[kKindCount];
uint64_t s_lower_hooks[kKindCount];
std::atomic<uint64_t> s_next_hooks[kKindCount];
uint64_t s_lower_table;

ProfileBlob s_profiles[2];
std::atomic<const ProfileBlob *> s_published_profile{nullptr};
std::atomic<const ProfileBlob *> s_acked_profile{nullptr};
uint32_t s_profile_generation;
std::atomic<bool> s_profile_enabled{false};

std::atomic<int> s_compute_busy{0};
const ProfileBlob *s_engine_profile;
uint32_t s_heartbeat_seen = ~0u;
uint64_t s_heartbeat_us;

struct Result {
  PadState pad;
  uint8_t replace;
};
std::atomic<uint32_t> s_result_sequence{0};
Result s_cached_result;

uint64_t s_scan_us;
size_t s_scanned_modules;

std::atomic<int32_t> s_foreground_handle{-1};
int32_t (*s_get_handle)(int32_t user, int32_t type, int32_t index);
int (*s_get_foreground_user)(int32_t *user);
uint64_t s_handle_check_us;

std::atomic<bool> s_intercepted{false};

PadState NeutralState() {
  PadState state{};
  state.lx = state.ly = state.rx = state.ry = 128;
  return state;
}

bool ComputeState(Result *out) {
  if (s_compute_busy.exchange(1, std::memory_order_acquire)) {
    for (int i = 0; i < 4; ++i) {
      const uint32_t sequence =
          s_result_sequence.load(std::memory_order_acquire);
      if (sequence & 1)
        continue;
      Result copy;
      memcpy(&copy, &s_cached_result, sizeof(copy));
      std::atomic_thread_fence(std::memory_order_acquire);
      if (s_result_sequence.load(std::memory_order_relaxed) == sequence) {
        *out = copy;
        return copy.pad.active != 0;
      }
    }
    return false;
  }
  const ProfileBlob *profile =
      s_published_profile.load(std::memory_order_acquire);
  Result result{NeutralState(), 0};
  const bool reset = s_intercepted.exchange(false, std::memory_order_acq_rel);
  if (!profile || !profile->enabled) {
    s_engine_profile = nullptr;
  } else {
    const uint32_t heartbeat =
        __atomic_load_n(&s_control->heartbeat, __ATOMIC_RELAXED);
    const uint64_t now = agent::NowUs();
    if (heartbeat != s_heartbeat_seen) {
      s_heartbeat_seen = heartbeat;
      s_heartbeat_us = now;
    }
    if (now - s_heartbeat_us <= kStaleHeartbeatUs) {
      const bool changed = profile != s_engine_profile || reset;
      s_engine_profile = profile;
      s_tick(profile, changed, &result.pad);
      const uint32_t status =
          __atomic_load_n(&s_control->agent_status, __ATOMIC_RELAXED);
      result.replace = !profile->merge_real_pad &&
                       (status & (kStatusMouseOpen | kStatusKeyboardOpen));
    } else {
      s_engine_profile = nullptr;
    }
  }
  s_acked_profile.store(profile, std::memory_order_release);
  s_result_sequence.fetch_add(1, std::memory_order_relaxed);
  std::atomic_thread_fence(std::memory_order_release);
  memcpy(&s_cached_result, &result, sizeof(result));
  s_result_sequence.fetch_add(1, std::memory_order_release);
  s_compute_busy.store(0, std::memory_order_release);
  *out = result;
  return result.pad.active != 0;
}

void MergeState(uint8_t *data, const PadState &ours, bool replace) {
  uint32_t buttons;
  memcpy(&buttons, data, sizeof(buttons));
  if (replace)
    buttons = ours.buttons;
  else
    buttons |= ours.buttons;
  memcpy(data, &buttons, sizeof(buttons));
  const uint8_t axes[4] = {ours.lx, ours.ly, ours.rx, ours.ry};
  for (int i = 0; i < 4; ++i) {
    const int real = data[4 + i] - 128;
    const int mine = axes[i] - 128;
    if (replace || mine * mine > real * real)
      data[4 + i] = axes[i];
  }
  if (replace || ours.l2 > data[8])
    data[8] = ours.l2;
  if (replace || ours.r2 > data[9])
    data[9] = ours.r2;
}

void ApplyState(void *data, int count, uint32_t stride) {
  auto *sample = static_cast<uint8_t *>(data);
  Result result;
  int enabled = -1;
  for (int i = 0; i < count; ++i, sample += stride) {
    uint32_t buttons;
    memcpy(&buttons, sample, sizeof(buttons));
    if (buttons & kPadIntercepted) {
      s_intercepted.store(true, std::memory_order_release);
      agent::InputDiscard();
      continue;
    }
    if (enabled < 0)
      enabled = ComputeState(&result);
    if (!enabled)
      return;
    MergeState(sample, result.pad, result.replace);
  }
}

bool IsForegroundPad(int32_t handle) {
  const int32_t ours = s_foreground_handle.load(std::memory_order_relaxed);
  return ours < 0 || handle == ours;
}

template <Kind K> int HookState(int32_t handle, void *data) {
  using Fn = int (*)(int32_t, void *);
  const int rc = reinterpret_cast<Fn>(
      s_next_hooks[K].load(std::memory_order_acquire))(handle, data);
  if (rc == 0 && data && IsForegroundPad(handle))
    ApplyState(data, 1, kReadCalls[K].stride);
  return rc;
}

template <Kind K> int HookRead(int32_t handle, void *data, int32_t number) {
  using Fn = int (*)(int32_t, void *, int32_t);
  const int rc = reinterpret_cast<Fn>(
      s_next_hooks[K].load(std::memory_order_acquire))(handle, data, number);
  if (rc > 0 && data && IsForegroundPad(handle)) {
    const int count = rc < number ? rc : number;
    ApplyState(data, count, kReadCalls[K].stride);
  }
  return rc;
}

template <typename Fn>
void BindSymbol(Fn &target, uint32_t module, const char *name) {
  const intptr_t address = kernel_dynlib_dlsym(getpid(), module, name);
  target = address > 0 ? reinterpret_cast<Fn>(address) : nullptr;
}

bool ResolveReads() {
  uint32_t pad = 0;
  if (kernel_dynlib_handle(getpid(), "libScePad.sprx", &pad) != 0)
    return false;
  s_get_handle = nullptr;
  BindSymbol(s_get_handle, pad, "scePadGetHandle");
  s_get_foreground_user = nullptr;
  uint32_t users = 0;
  if (kernel_dynlib_handle(getpid(), "libSceUserService.sprx", &users) == 0)
    BindSymbol(s_get_foreground_user, users, "sceUserServiceGetForegroundUser");
  for (uint32_t k = 0; k < kKindCount; ++k) {
    intptr_t address = kernel_dynlib_dlsym(getpid(), pad, kReadCalls[k].name);
    if (address <= 0)
      address = kernel_dynlib_resolve(getpid(), pad, kReadCalls[k].nid);
    s_real_reads[k] = address > 0 ? uint64_t(address) : 0;
    s_next_hooks[k].store(s_real_reads[k], std::memory_order_relaxed);
  }
  s_our_hooks[kReadState] =
      reinterpret_cast<uint64_t>(&HookState<kReadState>);
  s_our_hooks[kRead] = reinterpret_cast<uint64_t>(&HookRead<kRead>);
  s_our_hooks[kReadStateExt] =
      reinterpret_cast<uint64_t>(&HookState<kReadStateExt>);
  s_our_hooks[kReadExt] = reinterpret_cast<uint64_t>(&HookRead<kReadExt>);
  return s_real_reads[kReadState] || s_real_reads[kRead] ||
         s_real_reads[kReadStateExt] || s_real_reads[kReadExt];
}

ControlPage *FindExistingControlPage() {
  return reinterpret_cast<ControlPage *>(FindPage(
      sizeof(ControlPage), [](uint64_t start) {
        const auto *page = reinterpret_cast<const ControlPage *>(start);
        return page->magic == kControlMagic &&
               page->layout_version == kControlLayoutVersion &&
               page->page_size >= sizeof(ControlPage);
      }));
}

void FindLowerLayer() {
  namespace ds4 = aniketos::ds4;
  const uint64_t page = FindPage(ds4::kControlBytes, [](uint64_t start) {
    const auto *page = reinterpret_cast<const ds4::ControlPage *>(start);
    return page->magic == ds4::kControlMagic &&
           page->layout == ds4::kControlLayout &&
           (page->status & ds4::kStatusBridging);
  });
  if (page)
    __atomic_store_n(&s_control->lower_layer,
                     page + offsetof(ds4::ControlPage, read_hooks),
                     __ATOMIC_RELEASE);
}

void FollowLowerLayer() {
  const uint64_t table =
      __atomic_load_n(&s_control->lower_layer, __ATOMIC_ACQUIRE);
  if (table == s_lower_table)
    return;
  uint32_t prot = 0;
  if (table && !Readable(table, sizeof(uint64_t) * kKindCount, &prot))
    return;
  s_lower_table = table;
  for (uint32_t k = 0; k < kKindCount; ++k) {
    const uint64_t lower =
        table && s_real_reads[k]
            ? reinterpret_cast<const uint64_t *>(table)[k]
            : 0;
    s_lower_hooks[k] = lower;
    s_next_hooks[k].store(lower ? lower : s_real_reads[k],
                          std::memory_order_release);
  }
  s_scanned_modules = 0;
}

bool MapControlPage() {
  if (ControlPage *page = FindExistingControlPage()) {
    s_control = page;
    return true;
  }
  void *mapped = mmap(reinterpret_cast<void *>(kControlHint), kControlMapSize,
                      PROT_READ | PROT_WRITE, MAP_ANON | MAP_PRIVATE, -1, 0);
  if (mapped == MAP_FAILED)
    return false;
  s_control = static_cast<ControlPage *>(mapped);
  memset(s_control, 0, kControlMapSize);
  s_control->layout_version = kControlLayoutVersion;
  s_control->page_size = static_cast<uint32_t>(kControlMapSize);
  __atomic_store_n(&s_control->magic, kControlMagic, __ATOMIC_RELEASE);
  return true;
}

void TakeOver() {
  uint32_t kept = 0;
  const uint32_t raw_count =
      __atomic_load_n(&s_control->hook_count, __ATOMIC_ACQUIRE);
  const uint32_t count = raw_count < uint32_t(kMaxHookSlots)
                             ? raw_count
                             : uint32_t(kMaxHookSlots);
  for (uint32_t i = 0; i < count; ++i) {
    const uint32_t kind = s_control->hook_kinds[i];
    const uint64_t slot = s_control->hook_slots[i];
    const uint64_t original = s_control->hook_originals[i];
    uint32_t prot = 0;
    uint32_t original_prot = 0;
    if (kind >= kKindCount || !s_real_reads[kind] ||
        !(original == s_real_reads[kind] ||
          (original && Mapped(original, &original_prot) &&
           (original_prot & PROT_EXEC))) ||
        (slot & 7) || !Mapped(slot, &prot) || (prot & PROT_EXEC) ||
        !(prot & PROT_READ))
      continue;
    const uint64_t current = __atomic_load_n(
        reinterpret_cast<const uint64_t *>(slot), __ATOMIC_ACQUIRE);
    uint32_t target_prot = 0;
    if (current != s_real_reads[kind] &&
        !(Mapped(current, &target_prot) && (target_prot & PROT_EXEC)))
      continue;
    if (!WriteSlot(slot, prot, [slot, kind] {
          __atomic_store_n(reinterpret_cast<uint64_t *>(slot),
                           s_our_hooks[kind], __ATOMIC_RELEASE);
        }))
      continue;
    s_control->hook_slots[kept] = slot;
    s_control->hook_originals[kept] = original;
    s_control->hook_kinds[kept] = kind;
    ++kept;
  }
  __atomic_store_n(&s_control->hook_count, kept, __ATOMIC_RELEASE);
  if (!kept)
    __atomic_and_fetch(&s_control->agent_status, ~kStatusHooked,
                       __ATOMIC_RELEASE);
}

void PatchSegment(const ModuleSegment &segment) {
  auto *words = reinterpret_cast<uint64_t *>(segment.address);
  uint32_t prot = 0;
  if (!Readable(segment.address, segment.size, &prot))
    return;
  bool writable = prot & PROT_WRITE;
  bool made_writable = false;
  bool full = false;
  for (uint32_t w = 0; w < segment.size / 8 && !full && !Superseded(); ++w) {
    const uint64_t value = __atomic_load_n(&words[w], __ATOMIC_RELAXED);
    for (uint32_t k = 0; k < kKindCount; ++k) {
      if (!s_real_reads[k] ||
          (value != s_real_reads[k] &&
           !(s_lower_hooks[k] && value == s_lower_hooks[k])))
        continue;
      const uint32_t index =
          __atomic_load_n(&s_control->hook_count, __ATOMIC_RELAXED);
      if (index >= uint32_t(kMaxHookSlots)) {
        full = true;
        break;
      }
      if (!writable) {
        if (kernel_mprotect(getpid(), segment.address, segment.size,
                            PROT_READ | PROT_WRITE) != 0)
          return;
        writable = made_writable = true;
      }
      uint64_t expected = value;
      if (!__atomic_compare_exchange_n(&words[w], &expected, s_our_hooks[k],
                                       false, __ATOMIC_ACQ_REL,
                                       __ATOMIC_RELAXED))
        break;
      s_control->hook_slots[index] = reinterpret_cast<uint64_t>(&words[w]);
      s_control->hook_originals[index] = value;
      s_control->hook_kinds[index] = k;
      __atomic_store_n(&s_control->hook_count, index + 1, __ATOMIC_RELEASE);
      break;
    }
  }
  if (made_writable)
    kernel_mprotect(getpid(), segment.address, segment.size, prot);
}

void ScanModules() {
  int32_t handles[kMaxModules];
  const size_t count = ListModules(handles);
  if (count == s_scanned_modules)
    return;
  s_scanned_modules = count;
  ForEachGameSegment(handles, count,
                     [](const ModuleSegment &segment, const char *) {
                       PatchSegment(segment);
                       return true;
                     });
  if (__atomic_load_n(&s_control->hook_count, __ATOMIC_ACQUIRE))
    __atomic_or_fetch(&s_control->agent_status, kStatusHooked,
                      __ATOMIC_RELEASE);
}

void CopyProfile() {
  const uint32_t generation =
      __atomic_load_n(&s_control->profile_generation, __ATOMIC_ACQUIRE);
  const ProfileBlob *current =
      s_published_profile.load(std::memory_order_relaxed);
  if ((generation & 1) || generation == s_profile_generation ||
      s_acked_profile.load(std::memory_order_acquire) != current)
    return;
  ProfileBlob *spare =
      current == &s_profiles[0] ? &s_profiles[1] : &s_profiles[0];
  memcpy(spare, &s_control->profile, sizeof(*spare));
  std::atomic_thread_fence(std::memory_order_acquire);
  if (__atomic_load_n(&s_control->profile_generation, __ATOMIC_RELAXED) !=
      generation)
    return;
  s_profile_generation = generation;
  const bool valid = spare->magic == kBlobMagic &&
                     spare->version == kBlobVersion &&
                     spare->size == sizeof(ProfileBlob);
  s_published_profile.store(valid ? spare : nullptr,
                            std::memory_order_release);
  s_profile_enabled.store(valid && spare->enabled, std::memory_order_relaxed);
}

}

bool Init(TickFn tick, LogFn) {
  s_tick = tick;
  if (!tick || !ResolveReads() || !MapControlPage())
    return false;
  s_agent_generation =
      __atomic_add_fetch(&s_control->agent_generation, 1u, __ATOMIC_ACQ_REL);
  if (!__atomic_load_n(&s_control->lower_layer, __ATOMIC_ACQUIRE))
    FindLowerLayer();
  FollowLowerLayer();
  TakeOver();
  ScanModules();
  s_scan_us = agent::NowUs();
  return true;
}

void Service() {
  if (!s_control || Superseded())
    return;
  CopyProfile();
  FollowLowerLayer();
  const uint64_t now = agent::NowUs();
  if (now - s_handle_check_us >= kHandleCheckIntervalUs && s_get_handle &&
      s_get_foreground_user) {
    s_handle_check_us = now;
    int32_t user = -1;
    int32_t handle = -1;
    if (s_get_foreground_user(&user) == 0 && user >= 0)
      handle = s_get_handle(user, 0, 0);
    s_foreground_handle.store(handle >= 0 ? handle : -1,
                              std::memory_order_relaxed);
  }
  if (now - s_scan_us >= kRescanIntervalUs) {
    s_scan_us = now;
    ScanModules();
  }
}

bool Superseded() {
  return s_control &&
         __atomic_load_n(&s_control->agent_generation, __ATOMIC_ACQUIRE) !=
             s_agent_generation;
}

bool ProfileEnabled() {
  return s_profile_enabled.load(std::memory_order_relaxed);
}

void Unhook() {
  if (!s_control || Superseded())
    return;
  const uint32_t raw_count =
      __atomic_load_n(&s_control->hook_count, __ATOMIC_ACQUIRE);
  const uint32_t count = raw_count < uint32_t(kMaxHookSlots)
                             ? raw_count
                             : uint32_t(kMaxHookSlots);
  for (uint32_t i = 0; i < count; ++i) {
    const uint32_t kind = s_control->hook_kinds[i];
    if (kind < kKindCount) {
      const uint64_t target =
          s_lower_hooks[kind] ? s_lower_hooks[kind]
                              : s_control->hook_originals[i];
      SwapSlot(reinterpret_cast<uint64_t *>(s_control->hook_slots[i]),
               s_our_hooks[kind], target);
    }
  }
  __atomic_store_n(&s_control->hook_count, 0u, __ATOMIC_RELEASE);
  __atomic_and_fetch(&s_control->agent_status, ~kStatusHooked,
                     __ATOMIC_RELEASE);
}

void SwapSlot(uint64_t *slot, uint64_t from, uint64_t to) {
  aniketos::game_agent::SwapSlot(slot, from, to);
}

ControlPage *Control() { return s_control; }

int FindImportSlots(const void *fn, uint64_t **out, int max) {
  if (!fn || !out || max <= 0)
    return 0;
  int32_t handles[kMaxModules];
  size_t count = 0;
  if (sceKernelGetModuleList(handles, kMaxModules, &count) != 0 ||
      count > kMaxModules)
    return 0;
  const uint64_t target = reinterpret_cast<uint64_t>(fn);
  int found = 0;
  ForEachGameSegment(handles, count,
                     [&](const ModuleSegment &segment, const char *) {
                       uint32_t prot = 0;
                       if (!Readable(segment.address, segment.size, &prot))
                         return true;
                       auto *words =
                           reinterpret_cast<uint64_t *>(segment.address);
                       bool writable = prot & PROT_WRITE;
                       for (uint32_t w = 0;
                            w < segment.size / 8 && found < max; ++w) {
                         if (__atomic_load_n(&words[w], __ATOMIC_RELAXED) !=
                             target)
                           continue;
                         if (!writable) {
                           if (kernel_mprotect(getpid(), segment.address,
                                               segment.size,
                                               PROT_READ | PROT_WRITE) != 0)
                             break;
                           writable = true;
                         }
                         out[found++] = &words[w];
                       }
                       return found < max;
                     });
  return found;
}

}
