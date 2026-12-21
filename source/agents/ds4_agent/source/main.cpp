/* SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Which calls are answered and how (state and queued reads, controller
 * information, trigger effects) follows PoorDS4 0.2.0
 * (https://github.com/ItsBlurf/PoorDS4, by ItsBlurf, GPL-3.0-or-later;
 * payload/wireless_ds4.c: game_pad_*_stub), which builds on Ghostcontrol by
 * StonedModder. PoorDS4 finds the handle's user in libScePad's private
 * client table, by firmware; here the user is asked for by scePadGetHandle.
 */

#include <arpa/inet.h>
#include <atomic>
#include <errno.h>
#include <netinet/in.h>
#include <pthread.h>
#include <stdint.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

#include <aniketos/ds4_bridge.hpp>
#include <aniketos/game_agent.hpp>
#include <aniketos/kbm_types.hpp>

namespace {

using namespace aniketos::ds4;
using namespace aniketos::game_agent;

uint64_t NowUs() {
  timespec now;
  clock_gettime(CLOCK_MONOTONIC, &now);
  return static_cast<uint64_t>(now.tv_sec) * 1000000u +
         static_cast<uint64_t>(now.tv_nsec) / 1000u;
}

enum Call : uint32_t {
  kReadState,
  kRead,
  kReadStateExt,
  kReadExt,
  kDataInternal,
  kInfo,
  kExtInfo,
  kTriggerState,
  kSetTrigger,
  kCallCount,
};

constexpr struct {
  const char *name;
  const char *nid;
} kCalls[kCallCount] = {
    {"scePadReadState", "YndgXqQVV7c"},
    {"scePadRead", "q1cHNfGycLI"},
    {"scePadReadStateExt", "5Wf4q349s+Q"},
    {"scePadReadExt", "QjwkT2Ycmew"},
    {"scePadGetDataInternal", "Uq6LgTJEmQs"},
    {"scePadGetControllerInformation", "gjP9-KQzoUk"},
    {"scePadGetExtControllerInformation", "hGbf2QTBmqc"},
    {"scePadGetTriggerEffectState", "znaWI0gpuo8"},
    {"scePadSetTriggerEffect", "2JgFB2n9oUM"},
};
static_assert(kReadExt + 1 == kLayerReads, "layer reads");

uint64_t s_real[kCallCount];
uint64_t s_hook[kCallCount];
int32_t (*s_get_handle)(int32_t user, int32_t type, int32_t index);

ControlPage *s_ctl;
std::atomic<bool> s_bridging{false};

constexpr uint64_t PackIdentity(int32_t user, int32_t handle) {
  return (static_cast<uint64_t>(static_cast<uint32_t>(user)) << 32) |
         static_cast<uint32_t>(handle);
}

constexpr int32_t IdentityUser(uint64_t identity) {
  return static_cast<int32_t>(identity >> 32);
}

constexpr int32_t IdentityHandle(uint64_t identity) {
  return static_cast<int32_t>(static_cast<uint32_t>(identity));
}

struct Feed {
  std::atomic<uint64_t> identity{PackIdentity(-1, -1)};
  std::atomic<uint32_t> lock{0};
  std::atomic<uint32_t> delivered{0};
  PadData pad;
  uint32_t sequence;
  uint64_t received_us;
};
Feed s_feeds[kMaxPads];

bool FindFreshSample(int32_t handle, PadData *pad, uint32_t *sequence,
                     Feed **feed) {
  if (handle < 0 || !s_bridging.load(std::memory_order_relaxed))
    return false;
  for (Feed &entry : s_feeds) {
    const uint64_t identity = entry.identity.load(std::memory_order_acquire);
    if (IdentityHandle(identity) != handle)
      continue;
    for (int tries = 0; tries < 8; ++tries) {
      const uint32_t before = entry.lock.load(std::memory_order_acquire);
      if (before & 1)
        continue;
      memcpy(pad, &entry.pad, sizeof(*pad));
      const uint32_t sent = entry.sequence;
      const uint64_t at = entry.received_us;
      std::atomic_thread_fence(std::memory_order_acquire);
      if (entry.lock.load(std::memory_order_relaxed) != before)
        continue;
      if (entry.identity.load(std::memory_order_acquire) != identity)
        return false;
      if (NowUs() - at > kSampleLifeUs)
        return false;
      *sequence = sent;
      *feed = &entry;
      return true;
    }
    return false;
  }
  return false;
}

void CountRead(bool translated) {
  __atomic_fetch_add(translated ? &s_ctl->translated : &s_ctl->intercepted, 1,
                     __ATOMIC_RELAXED);
}

template <Call C> int32_t HookState(int32_t handle, void *data) {
  using Fn = int32_t (*)(int32_t, void *);
  const int32_t rc = reinterpret_cast<Fn>(s_real[C])(handle, data);
  PadData pad;
  uint32_t sequence;
  Feed *feed;
  if (!data || !FindFreshSample(handle, &pad, &sequence, &feed))
    return rc;
  bool translated;
  const int32_t answer = AnswerState(rc, data, pad, &translated);
  CountRead(translated);
  return answer;
}

template <Call C> int32_t HookQueue(int32_t handle, void *data, int32_t num) {
  using Fn = int32_t (*)(int32_t, void *, int32_t);
  const int32_t rc = reinterpret_cast<Fn>(s_real[C])(handle, data, num);
  PadData pad;
  uint32_t sequence;
  Feed *feed;
  if (!data || num < 1 || num > 64 ||
      !FindFreshSample(handle, &pad, &sequence, &feed))
    return rc;
  uint32_t delivered = feed->delivered.load(std::memory_order_relaxed);
  bool translated;
  const int32_t answer =
      AnswerQueue(rc, data, pad, sequence, &delivered, &translated);
  feed->delivered.store(delivered, std::memory_order_relaxed);
  if (answer != 0)
    CountRead(translated);
  return answer;
}

template <Call C> int32_t HookInfo(int32_t handle, void *info) {
  using Fn = int32_t (*)(int32_t, void *);
  const int32_t rc = reinterpret_cast<Fn>(s_real[C])(handle, info);
  PadData pad;
  uint32_t sequence;
  Feed *feed;
  if (!info || !FindFreshSample(handle, &pad, &sequence, &feed))
    return rc;
  __atomic_fetch_add(&s_ctl->info_answers, 1, __ATOMIC_RELAXED);
  return AnswerControllerInfo(rc, static_cast<uint8_t *>(info), pad.count,
                              C == kExtInfo);
}

int32_t HookTriggerState(int32_t handle, void *state) {
  using Fn = int32_t (*)(int32_t, void *);
  const int32_t rc = reinterpret_cast<Fn>(s_real[kTriggerState])(handle, state);
  PadData pad;
  uint32_t sequence;
  Feed *feed;
  if (rc == 0 || !state ||
      !FindFreshSample(handle, &pad, &sequence, &feed))
    return rc;
  memset(state, 0, 8);
  return 0;
}

int32_t HookSetTrigger(int32_t handle, const void *effect) {
  using Fn = int32_t (*)(int32_t, const void *);
  const int32_t rc =
      reinterpret_cast<Fn>(s_real[kSetTrigger])(handle, effect);
  PadData pad;
  uint32_t sequence;
  Feed *feed;
  return rc != 0 &&
                 FindFreshSample(handle, &pad, &sequence, &feed)
             ? 0
             : rc;
}

bool Resolve() {
  uint32_t pad = 0;
  if (kernel_dynlib_handle(getpid(), "libScePad.sprx", &pad) != 0)
    return false;
  for (uint32_t c = 0; c < kCallCount; ++c) {
    intptr_t address = kernel_dynlib_dlsym(getpid(), pad, kCalls[c].name);
    if (address <= 0)
      address = kernel_dynlib_resolve(getpid(), pad, kCalls[c].nid);
    s_real[c] = address > 0 ? uint64_t(address) : 0;
  }
  intptr_t get = kernel_dynlib_dlsym(getpid(), pad, "scePadGetHandle");
  if (get <= 0)
    get = kernel_dynlib_resolve(getpid(), pad, "u1GRHp+oWoY");
  s_get_handle =
      get > 0 ? reinterpret_cast<decltype(s_get_handle)>(get) : nullptr;
  s_hook[kReadState] = reinterpret_cast<uint64_t>(&HookState<kReadState>);
  s_hook[kRead] = reinterpret_cast<uint64_t>(&HookQueue<kRead>);
  s_hook[kReadStateExt] =
      reinterpret_cast<uint64_t>(&HookState<kReadStateExt>);
  s_hook[kReadExt] = reinterpret_cast<uint64_t>(&HookQueue<kReadExt>);
  s_hook[kDataInternal] = reinterpret_cast<uint64_t>(&HookState<kDataInternal>);
  s_hook[kInfo] = reinterpret_cast<uint64_t>(&HookInfo<kInfo>);
  s_hook[kExtInfo] = reinterpret_cast<uint64_t>(&HookInfo<kExtInfo>);
  s_hook[kTriggerState] = reinterpret_cast<uint64_t>(&HookTriggerState);
  s_hook[kSetTrigger] = reinterpret_cast<uint64_t>(&HookSetTrigger);
  return s_get_handle && (s_real[kReadState] || s_real[kRead]);
}

struct Slot {
  uint64_t *address;
  uint32_t call;
};
constexpr uint32_t kMaxSlots = 64;
Slot s_slots[kMaxSlots];
uint32_t s_slot_count;
size_t s_scanned_modules;

bool HookSegment(const ModuleSegment &segment) {
  uint32_t prot = 0;
  if (!Readable(segment.address, segment.size, &prot))
    return true;
  auto *words = reinterpret_cast<uint64_t *>(segment.address);
  for (uint32_t w = 0; w < segment.size / 8; ++w) {
    const uint64_t word =
        __atomic_load_n(&words[w], __ATOMIC_RELAXED);
    for (uint32_t c = 0; c < kCallCount; ++c) {
      if (!s_real[c] || word != s_real[c])
        continue;
      if (s_slot_count >= kMaxSlots)
        return false;
      uint64_t *slot = &words[w];
      SwapSlot(slot, s_real[c], s_hook[c]);
      if (__atomic_load_n(slot, __ATOMIC_ACQUIRE) != s_hook[c])
        break;
      s_slots[s_slot_count++] = {slot, c};
      break;
    }
  }
  return true;
}

void HookImports() {
  int32_t handles[kMaxModules];
  const size_t count = ListModules(handles);
  if (count == s_scanned_modules)
    return;
  s_scanned_modules = count;
  ForEachGameSegment(handles, count,
                     [](const ModuleSegment &segment, const char *) {
                       return HookSegment(segment);
                     });
  __atomic_store_n(&s_ctl->hook_count, s_slot_count, __ATOMIC_RELEASE);
}

void RestoreImports() {
  for (uint32_t i = 0; i < s_slot_count; ++i)
    SwapSlot(s_slots[i].address, s_hook[s_slots[i].call],
             s_real[s_slots[i].call]);
  s_slot_count = 0;
  s_scanned_modules = 0;
  __atomic_store_n(&s_ctl->hook_count, 0u, __ATOMIC_RELEASE);
}

void SetLowerLayer(bool on) {
  namespace kbm = aniketos::kbm;
  const uint64_t page = FindPage(sizeof(kbm::ControlPage), [](uint64_t start) {
    const auto *control = reinterpret_cast<const kbm::ControlPage *>(start);
    return control->magic == kbm::kControlMagic &&
           control->layout_version == kbm::kControlLayoutVersion;
  });
  if (page) {
    __atomic_store_n(
        &reinterpret_cast<kbm::ControlPage *>(page)->lower_layer,
        on ? reinterpret_cast<uint64_t>(s_ctl->read_hooks) : 0,
        __ATOMIC_RELEASE);
  }
}

int s_socket = -1;
pthread_t s_receiver;
std::atomic<bool> s_receiver_stop{false};

int OpenSocket() {
  const int fd = socket(AF_INET, SOCK_DGRAM, 0);
  if (fd < 0) {
    __atomic_store_n(&s_ctl->last_error, errno, __ATOMIC_RELAXED);
    return -1;
  }
  sockaddr_in address{};
  address.sin_len = sizeof(address);
  address.sin_family = AF_INET;
  address.sin_port = htons(kPort);
  address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  const timeval timeout{0, 250000};
  if (bind(fd, reinterpret_cast<sockaddr *>(&address), sizeof(address)) != 0 ||
      setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout)) != 0) {
    __atomic_store_n(&s_ctl->last_error, errno, __ATOMIC_RELAXED);
    close(fd);
    return -1;
  }
  __atomic_store_n(&s_ctl->last_error, 0, __ATOMIC_RELAXED);
  return fd;
}

void StorePacket(const Packet &packet) {
  const uint64_t now = NowUs();
  Feed *feed = nullptr;
  Feed *spare = nullptr;
  for (Feed &entry : s_feeds) {
    const uint64_t identity = entry.identity.load(std::memory_order_relaxed);
    const int32_t user = IdentityUser(identity);
    if (user == packet.user_id) {
      feed = &entry;
      break;
    }
    if (!spare && (user < 0 || now - entry.received_us > 4 * kSampleLifeUs))
      spare = &entry;
  }
  const bool reuse = !feed;
  if (reuse) {
    if (!spare)
      return;
    feed = spare;
  }
  feed->lock.fetch_add(1, std::memory_order_relaxed);
  std::atomic_thread_fence(std::memory_order_release);
  if (reuse) {
    feed->identity.store(PackIdentity(packet.user_id, -1),
                         std::memory_order_release);
    feed->delivered.store(0, std::memory_order_relaxed);
  }
  feed->pad = packet.pad;
  feed->sequence = packet.sequence;
  feed->received_us = now;
  feed->lock.fetch_add(1, std::memory_order_release);
  __atomic_store_n(&s_ctl->user_id, packet.user_id, __ATOMIC_RELAXED);
  __atomic_fetch_add(&s_ctl->packets, 1u, __ATOMIC_RELAXED);
}

void *ReceiverLoop(void *) {
  uint8_t data[sizeof(Packet) + 8];
  while (!s_receiver_stop.load(std::memory_order_acquire)) {
    if (s_socket < 0) {
      for (int i = 0; i < 4 && !s_receiver_stop.load(); ++i)
        usleep(250000);
      s_socket = OpenSocket();
      continue;
    }
    const ssize_t received =
        recvfrom(s_socket, data, sizeof(data), 0, nullptr, nullptr);
    if (received < 0) {
      if (errno == EAGAIN || errno == EINTR)
        continue;
      __atomic_store_n(&s_ctl->last_error, errno, __ATOMIC_RELAXED);
      close(s_socket);
      s_socket = -1;
      continue;
    }
    if (!ValidPacket(data, static_cast<size_t>(received)))
      continue;
    Packet packet;
    memcpy(&packet, data, sizeof(packet));
    StorePacket(packet);
  }
  return nullptr;
}

void ResolveHandles() {
  for (Feed &entry : s_feeds) {
    uint64_t identity = entry.identity.load(std::memory_order_acquire);
    const int32_t user = IdentityUser(identity);
    if (user < 0)
      continue;
    int32_t handle = s_get_handle(user, 0, 0);
    if (handle < 0)
      handle = -1;
    const uint64_t updated = PackIdentity(user, handle);
    if (!entry.identity.compare_exchange_strong(
            identity, updated, std::memory_order_acq_rel,
            std::memory_order_acquire))
      continue;
    if (IdentityHandle(identity) != handle)
      __atomic_store_n(&s_ctl->handle, handle, __ATOMIC_RELAXED);
  }
}

bool Start() {
  s_socket = OpenSocket();
  if (s_socket < 0)
    return false;
  s_receiver_stop.store(false, std::memory_order_release);
  if (pthread_create(&s_receiver, nullptr, ReceiverLoop, nullptr) != 0) {
    close(s_socket);
    s_socket = -1;
    return false;
  }
  HookImports();
  s_bridging.store(true, std::memory_order_release);
  __atomic_or_fetch(&s_ctl->status, kStatusBridging, __ATOMIC_RELEASE);
  SetLowerLayer(true);
  return true;
}

void Stop() {
  s_bridging.store(false, std::memory_order_release);
  __atomic_and_fetch(&s_ctl->status, ~kStatusBridging, __ATOMIC_RELEASE);
  SetLowerLayer(false);
  RestoreImports();
  s_receiver_stop.store(true, std::memory_order_release);
  pthread_join(s_receiver, nullptr);
  if (s_socket >= 0)
    close(s_socket);
  s_socket = -1;
  for (Feed &entry : s_feeds)
    entry.identity.store(PackIdentity(-1, -1), std::memory_order_release);
}

bool MapControl() {
  void *mapped = mmap(reinterpret_cast<void *>(kControlHint), kControlBytes,
                      PROT_READ | PROT_WRITE, MAP_ANON | MAP_PRIVATE, -1, 0);
  if (mapped == MAP_FAILED)
    return false;
  s_ctl = static_cast<ControlPage *>(mapped);
  s_ctl->layout = kControlLayout;
  s_ctl->page_size = static_cast<uint32_t>(kControlBytes);
  s_ctl->user_id = -1;
  s_ctl->handle = -1;
  for (uint32_t k = 0; k < kLayerReads; ++k)
    s_ctl->read_hooks[k] = s_hook[k];
  __atomic_store_n(&s_ctl->magic, kControlMagic, __ATOMIC_RELEASE);
  return true;
}

[[noreturn]] void Park() {
  for (;;)
    sleep(3600);
}

}

int main() {
  for (int tries = 0; !Resolve(); sleep(1)) {
    if (++tries >= 30)
      Park();
  }
  if (!MapControl())
    Park();
  bool bridging = false;
  for (uint32_t round = 0;; ++round) {
    const uint32_t wanted = __atomic_load_n(&s_ctl->wanted, __ATOMIC_ACQUIRE);
    if (wanted == kSwitchOn && !bridging) {
      bridging = Start();
    } else if (wanted != kSwitchOn && bridging) {
      Stop();
      bridging = false;
    }
    if (wanted == kSwitchRetire) {
      __atomic_store_n(&s_ctl->magic, 0ull, __ATOMIC_RELEASE);
      Park();
    }
    if (bridging) {
      ResolveHandles();
      if (round % 12 == 0)
        HookImports();
    }
    usleep(250000);
  }
}
