#include "aniketos_shell/hardware/pad_speaker.hpp"

#include "hooked_funcs.hpp"
#include "x5guard/diag.hpp"
#include <aniketos/settings.hpp>

#include <ps5/kernel.h>

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <pthread.h>
#include <string>
#include <sys/mman.h>
#include <unistd.h>

extern "C" {
int sceKernelOpenEventFlag(void **flag, const char *name);
int sceKernelWaitEventFlag(void *flag, uint64_t pattern, uint32_t mode,
                           uint64_t *result, uint32_t *timeout_us);
int sceKernelCloseEventFlag(void *flag);
}

namespace PadSpeaker {
namespace {

namespace Diag = X5Guard::Diag;

constexpr int kPadSpeakerPortType = 4;
constexpr unsigned kFloatMonoFormat = 3;
constexpr unsigned kTickFrames = 256;
constexpr unsigned kSampleRate = 48000;
constexpr int kCaptureFinalMix = 0;
constexpr int kCapturePadSpeaker = 8;
constexpr uint32_t kPeriodBytes = kTickFrames * 2 * sizeof(float);
constexpr uint32_t kRingHeader = 0x10;
constexpr size_t kMinimumRingBytes = 0x1000;
constexpr uint32_t kWaitMode = 0x22;
constexpr uint64_t kWaitPattern = 1ull << 40;
constexpr int kResolveRetrySeconds = 5;
constexpr int kMaxResolveAttempts = 12;
constexpr int kDefaultRelayRetrySeconds = 5;
constexpr int kMixedRelayRetrySeconds = 60;
constexpr int kForegroundCheckTicks = 188;
constexpr int kWaitRetryLimit = 20;
constexpr uint32_t kWaitTimeoutUs = 2000;
constexpr useconds_t kPollSleepUs = 1000;
constexpr int kIdleTickLimit = 50;
constexpr uint32_t kLagTickLimit = 4;

using OpenFn = int (*)(int user, int type, int index, unsigned length,
                       unsigned rate, unsigned format);
using OutputFn = int (*)(int port, const void *samples);
using CloseFn = int (*)(int port);
using InitFn = int (*)();
using CaptureFn = int (*)(int type, void **address, size_t *size);

struct Api {
  OpenFn open = nullptr;
  OutputFn output = nullptr;
  CloseFn close = nullptr;
  CaptureFn capture = nullptr;
};

Api s_api;
bool s_resolved = false;
bool s_text_busy = false;
int s_resolve_attempts = 0;
time_t s_resolve_at = 0;

std::atomic<bool> s_running{false};
std::atomic<bool> s_stop{false};
time_t s_retry_at = 0;
std::atomic<int> s_retry_seconds{kDefaultRelayRetrySeconds};
bool s_mixed_reported = false;

struct ModuleInfo {
  uint64_t size;
  char name[256];
  struct {
    uint64_t address;
    uint32_t size;
    int32_t prot;
  } segments[4];
  uint32_t segment_count;
  uint8_t fingerprint[20];
};
static_assert(sizeof(ModuleInfo) == 0x160);

const uint8_t *find_bytes(const uint8_t *data, size_t length, const void *needle,
                          size_t needle_length) {
  if (needle_length > length)
    return nullptr;
  for (size_t i = 0; i <= length - needle_length; ++i) {
    if (std::memcmp(data + i, needle, needle_length) == 0)
      return data + i;
  }
  return nullptr;
}

CaptureFn find_capture(uint32_t module, std::string &evidence) {
  using GetModuleInfoFn = int (*)(uint32_t handle, ModuleInfo *info);
  uint32_t kernel = 0;
  bool kernel_found = false;
  {
    Diag::Probe probe;
    kernel_found = Diag::Note(
        Diag::Kind::Other, "module libkernel_sys.sprx",
        kernel_dynlib_handle(getpid(), "libkernel_sys.sprx", &kernel) == 0);
  }
  if (!kernel_found &&
      !Diag::Note(Diag::Kind::Other, "module libkernel.sprx",
                  kernel_dynlib_handle(getpid(), "libkernel.sprx", &kernel) == 0,
                  "neither libkernel_sys.sprx nor libkernel.sprx has a handle")) {
    evidence = "no libkernel handle";
    return nullptr;
  }

  const auto get_info = reinterpret_cast<GetModuleInfoFn>(
      kernel_dynlib_dlsym(getpid(), kernel, "sceKernelGetModuleInfo"));
  if (!Diag::Note(Diag::Kind::Symbol, "libkernel: sceKernelGetModuleInfo",
                  get_info != nullptr, "libkernel handle found, not exported")) {
    evidence = "no sceKernelGetModuleInfo";
    return nullptr;
  }

  ModuleInfo info{};
  info.size = sizeof(info);
  const int info_result = get_info(module, &info);
  if (info_result != 0 || info.segment_count == 0 || info.segment_count > 4) {
    char detail[96];
    std::snprintf(detail, sizeof(detail),
                  "sceKernelGetModuleInfo 0x%x, %u segments",
                  static_cast<unsigned>(info_result),
                  static_cast<unsigned>(info.segment_count));
    evidence = detail;
    return nullptr;
  }

  const uint8_t *text = nullptr;
  const uint8_t *name = nullptr;
  size_t text_size = 0;
  int text_prot = 0;
  for (uint32_t i = 0; i < info.segment_count; ++i) {
    const auto *start =
        reinterpret_cast<const uint8_t *>(info.segments[i].address);
    if (info.segments[i].prot & PROT_EXEC) {
      text = start;
      text_size = info.segments[i].size;
      text_prot = info.segments[i].prot;
    } else if (!name && (info.segments[i].prot & PROT_READ)) {
      name = find_bytes(start, info.segments[i].size, "socket_audio_%d", 16);
    }
  }

  const int protect =
      text && name ? kernel_mprotect(getpid(), reinterpret_cast<intptr_t>(text),
                                     text_size, PROT_READ | PROT_EXEC)
                   : -1;
  const bool readable = protect == 0;
  s_text_busy = text && name && !readable;
  CaptureFn found = nullptr;
  const uint8_t *reference = nullptr;
  bool prologue_found = false;
  uint32_t last_esi = 0;
  const auto text_address = reinterpret_cast<intptr_t>(text);
  const auto name_address = reinterpret_cast<intptr_t>(name);
  for (size_t i = 0; readable && !found && i + 7 <= text_size; ++i) {
    if ((text[i] & 0xfb) != 0x48 || text[i + 1] != 0x8d ||
        (text[i + 2] & 0xc7) != 0x05)
      continue;
    int32_t displacement = 0;
    std::memcpy(&displacement, text + i + 3, sizeof(displacement));
    if (text_address + static_cast<intptr_t>(i) + 7 + displacement !=
        name_address)
      continue;
    reference = text + i;
    for (size_t offset = 0; offset <= i && offset < 0x400; ++offset) {
      const size_t start = i - offset;
      if (std::memcmp(text + start, "\x55\x48\x89\xe5", 4) != 0)
        continue;
      prologue_found = true;
      for (size_t at = start; !found && at + 5 <= i; ++at) {
        if (text[at] != 0xbe)
          continue;
        uint32_t immediate = 0;
        std::memcpy(&immediate, text + at + 1, sizeof(immediate));
        last_esi = immediate;
        if (immediate >= 0x6e && immediate <= 0xff)
          found = reinterpret_cast<CaptureFn>(
              const_cast<uint8_t *>(text + start));
      }
      break;
    }
  }
  if (readable)
    (void)kernel_mprotect(getpid(), reinterpret_cast<intptr_t>(text),
                          text_size, text_prot);

  char detail[128];
  if (!text || !name) {
    std::snprintf(detail, sizeof(detail), "%s, %s",
                  text ? "text found" : "no executable segment",
                  name ? "string found" : "no socket_audio_%d string");
  } else if (!readable) {
    std::snprintf(detail, sizeof(detail),
                  "string found, text not readable (mprotect 0x%x)",
                  static_cast<unsigned>(protect));
  } else if (!reference) {
    std::snprintf(detail, sizeof(detail),
                  "string found, no lea references it");
  } else if (!prologue_found) {
    std::snprintf(detail, sizeof(detail),
                  "string found, lea found, no prologue within 0x400");
  } else {
    std::snprintf(detail, sizeof(detail),
                  "string found, lea found, prologue found, no mov esi >= 0x6e "
                  "(last mov esi 0x%x)",
                  last_esi);
  }
  evidence = detail;
  return found;
}

bool resolve_api() {
  if (s_resolved)
    return s_api.capture != nullptr;
  const time_t now = std::time(nullptr);
  if (now < s_resolve_at)
    return false;
  s_resolve_at = now + kResolveRetrySeconds;
  s_resolved = true;
  Diag::Scope scope("PadSpeaker");
  uint32_t module = 0;
  if (!Diag::Note(Diag::Kind::Other, "module libSceAudioOut.sprx",
                  kernel_dynlib_handle(getpid(), "libSceAudioOut.sprx",
                                       &module) == 0,
                  "not loaded in ShellUI")) {
    Diag::FeatureOff("PadSpeaker", "libSceAudioOut.sprx not loaded");
    return false;
  }
  const auto symbol = [&](const char *name) {
    return reinterpret_cast<void *>(
        kernel_dynlib_dlsym(getpid(), module, name));
  };
  s_api.open = reinterpret_cast<OpenFn>(symbol("sceAudioOutOpen"));
  s_api.output = reinterpret_cast<OutputFn>(symbol("sceAudioOutOutput"));
  s_api.close = reinterpret_cast<CloseFn>(symbol("sceAudioOutClose"));
  Diag::Note(Diag::Kind::Symbol, "libSceAudioOut: sceAudioOutOpen",
             s_api.open != nullptr, "module loaded, not exported");
  Diag::Note(Diag::Kind::Symbol, "libSceAudioOut: sceAudioOutOutput",
             s_api.output != nullptr, "module loaded, not exported");
  Diag::Note(Diag::Kind::Symbol, "libSceAudioOut: sceAudioOutClose",
             s_api.close != nullptr, "module loaded, not exported");
  const auto init = reinterpret_cast<InitFn>(symbol("sceAudioOutInit"));
  {
    Diag::Probe probe;
    Diag::Note(Diag::Kind::Symbol, "libSceAudioOut: sceAudioOutInit",
               init != nullptr);
  }
  if (init)
    (void)init();
  if (!s_api.open || !s_api.output || !s_api.close) {
    Diag::FeatureOff("PadSpeaker",
                     "sceAudioOutOpen/Output/Close not all exported");
  } else {
    std::string evidence;
    s_api.capture = find_capture(module, evidence);
    const bool retry = !s_api.capture && s_text_busy &&
                       ++s_resolve_attempts < kMaxResolveAttempts;
    if (retry)
      s_resolved = false;
    if (s_text_busy)
      evidence += ", try " + std::to_string(s_resolve_attempts) + " of " +
                  std::to_string(kMaxResolveAttempts);
    if (retry) {
      Diag::Probe probe;
      Diag::Note(Diag::Kind::Pattern, "libSceAudioOut: capture", false,
                 evidence);
    } else if (!Diag::Note(Diag::Kind::Pattern, "libSceAudioOut: capture",
                           s_api.capture != nullptr, evidence)) {
      Diag::FeatureOff("PadSpeaker",
                       "capture request not found in libSceAudioOut");
    }
  }
  return s_api.capture != nullptr;
}

void relay(const uint8_t *ring, size_t mapped_size, void *flag, int port,
           int user) {
  const uint32_t ring_size =
      *reinterpret_cast<const volatile uint32_t *>(ring);
  const auto *commit = reinterpret_cast<const volatile uint64_t *>(ring + 8);
  uint32_t read_offset = static_cast<uint32_t>(*commit >> 32);

  char layout[96];
  std::snprintf(layout, sizeof(layout),
                "header size 0x%x, write 0x%x, mapped 0x%zx", ring_size,
                read_offset, mapped_size);
  if (!Diag::Note(Diag::Kind::Pattern, "libSceAudioOut: capture ring layout",
                  ring_size <= mapped_size &&
                      ring_size >= kRingHeader + kPeriodBytes &&
                      read_offset >= kRingHeader && read_offset < ring_size,
                  layout))
    return;

  const uint32_t data_bytes = ring_size - kRingHeader;
  static float out[2][kTickFrames];
  float input[kTickFrames * 2];
  unsigned idle_ticks = 0;
  for (unsigned buffer = 0, tick = 1;
       !s_stop.load(std::memory_order_relaxed);
       buffer ^= 1, ++tick) {
    if (tick % kForegroundCheckTicks == 0) {
      int foreground = -1;
      if (sceUserServiceGetForegroundUser(&foreground) != 0 ||
          foreground != user)
        return;
    }
    uint32_t write_offset = 0;
    uint32_t available = 0;
    for (int tries = 0;; ++tries) {
      write_offset = static_cast<uint32_t>(*commit >> 32);
      if (write_offset < kRingHeader || write_offset >= ring_size)
        return;
      available = write_offset >= read_offset
                      ? write_offset - read_offset
                      : data_bytes - (read_offset - write_offset);
      if (available >= kPeriodBytes || tries > kWaitRetryLimit)
        break;
      uint32_t timeout = kWaitTimeoutUs;
      if (!flag ||
          sceKernelWaitEventFlag(flag, kWaitPattern, kWaitMode, nullptr,
                                 &timeout) != 0)
        usleep(kPollSleepUs);
    }
    if (available < kPeriodBytes) {
      if (++idle_ticks == kIdleTickLimit)
        return;
      std::memset(out[buffer], 0, sizeof(out[buffer]));
    } else {
      idle_ticks = 0;
      if (available > kLagTickLimit * kPeriodBytes) {
        read_offset = write_offset >= kRingHeader + kPeriodBytes
                          ? write_offset - kPeriodBytes
                          : write_offset + data_bytes - kPeriodBytes;
      }
      const uint32_t first_chunk =
          std::min(ring_size - read_offset, kPeriodBytes);
      std::memcpy(input, ring + read_offset, first_chunk);
      std::memcpy(reinterpret_cast<uint8_t *>(input) + first_chunk,
                  ring + kRingHeader, kPeriodBytes - first_chunk);
      read_offset += kPeriodBytes;
      if (read_offset >= ring_size)
        read_offset -= data_bytes;
      const float gain =
          0.5f * std::clamp(g_settings.pad_speaker_volume, 0, 100) / 100.0f;
      for (unsigned i = 0; i < kTickFrames; ++i)
        out[buffer][i] = gain * (input[2 * i] + input[2 * i + 1]);
    }
    if (s_api.output(port, out[buffer]) < 0)
      return;
  }
}

bool note_capture_ring(int result, const void *ring, size_t size) {
  const bool ok = result == 0 && ring && size >= kMinimumRingBytes;
  char detail[96] = "";
  if (result != 0 || !ring) {
    std::snprintf(detail, sizeof(detail),
                  "capture(0) returned 0x%x, ring %s",
                  static_cast<unsigned>(result), ring ? "mapped" : "missing");
  } else if (!ok) {
    std::snprintf(detail, sizeof(detail), "ring too small: 0x%zx", size);
  }
  return Diag::Note(Diag::Kind::Other, "libSceAudioOut: capture ring", ok,
                    detail);
}

void *relay_thread(void *) {
  Diag::Scope scope("PadSpeaker");
  void *ring = nullptr;
  size_t ring_size = 0;
  void *flag = nullptr;
  int user = -1;
  int port = -1;

  void *pad_ring = nullptr;
  size_t pad_ring_size = 0;
  const int pad_result =
      s_api.capture(kCapturePadSpeaker, &pad_ring, &pad_ring_size);
  if (pad_result == 0 && pad_ring) {
    munmap(pad_ring, pad_ring_size);
    s_retry_seconds.store(kMixedRelayRetrySeconds,
                          std::memory_order_relaxed);
    if (!s_mixed_reported) {
      Diag::FeatureOff("PadSpeaker",
                       "the pad speaker is part of the console mix here "
                       "(capture type 8 answered)");
    }
    s_mixed_reported = true;
  } else {
    const int mix_result =
        s_api.capture(kCaptureFinalMix, &ring, &ring_size);
    const bool ring_ok = note_capture_ring(mix_result, ring, ring_size);
    if (ring_ok) {
      if (sceUserServiceGetForegroundUser(&user) == 0 && user > 0 &&
          (port = s_api.open(user, kPadSpeakerPortType, 0, kTickFrames,
                             kSampleRate, kFloatMonoFormat)) >= 0) {
        if (!Diag::Note(Diag::Kind::Other, "event flag /evf_acap.full",
                        sceKernelOpenEventFlag(&flag, "/evf_acap.full") == 0,
                        "not opened"))
          flag = nullptr;
        relay(static_cast<const uint8_t *>(ring), ring_size, flag, port, user);
        s_api.output(port, nullptr);
        s_api.close(port);
        if (flag)
          sceKernelCloseEventFlag(flag);
      }
    } else if (mix_result != 0 || !ring) {
      ring = nullptr;
    }
  }
  if (ring)
    munmap(ring, ring_size);
  s_running.store(false, std::memory_order_release);
  return nullptr;
}

}

void Tick() {
  const bool wanted = g_settings.pad_speaker_mirror;
  if (!wanted) {
    s_stop.store(true, std::memory_order_relaxed);
    return;
  }
  if (s_running.load(std::memory_order_acquire))
    return;
  if (!resolve_api())
    return;
  const time_t now = std::time(nullptr);
  if (now < s_retry_at)
    return;
  s_retry_at = now + s_retry_seconds.load(std::memory_order_relaxed);
  s_stop.store(false, std::memory_order_relaxed);
  s_running.store(true, std::memory_order_release);
  pthread_t thread{};
  if (pthread_create(&thread, nullptr, relay_thread, nullptr) != 0) {
    s_running.store(false, std::memory_order_release);
    return;
  }
  pthread_detach(thread);
}

}
