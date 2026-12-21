#include "aniketos_shell/hardware/telemetry.hpp"

#include "aniketos_shell/hardware/firmware_version.hpp"
#include "aniketos_shell/hardware/memory_stats.hpp"
#include "aniketos_ui/monotonic_clock.hpp"
#include "external_symbols.hpp"
#include "x5guard/diag.hpp"
#include <aniketos/net.h>

#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <netinet/in.h>
#include <pthread.h>
#include <string>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/sysctl.h>
#include <time.h>
#include <unistd.h>

#ifndef CLOCK_UPTIME_PRECISE
#define CLOCK_UPTIME_PRECISE CLOCK_MONOTONIC
#endif

extern "C" {
int sceKernelGetCpuTemperature(int *out_celsius);
int sceKernelGetSocSensorTemperature(int sensor_id, int *out_celsius);
int sceRegMgrGetStr(int entity, char *out, size_t size);
}

namespace AniketosShell::Telemetry {
namespace {

constexpr float kFanRawMaximum = 1024.0f;
constexpr int kMinimumTemperature = 0;
constexpr int kMaximumTemperature = 130;
constexpr const char *kStoragePath = "/user";
constexpr int kConsoleNicknameRegistry = 0x02050000;
constexpr uint64_t kLivePeriodMs = 500;
constexpr uint64_t kRemoteLiveMs = 3000;
constexpr int kMinimumRefreshSeconds = 1;
constexpr int kMaximumRefreshSeconds = 10;

std::atomic<bool> s_started{false};
std::mutex s_start_mutex;
std::atomic<int> s_refresh_seconds{1};
std::atomic<bool> s_live_view{false};
std::atomic<uint64_t> s_remote_until_ms{0};
std::atomic<uint64_t> s_frame_count{0};
std::atomic<uint64_t> s_snapshot_reads{0};
std::atomic<uint64_t> s_sampled_at_ms{0};
std::mutex s_snapshot_mutex;
Snapshot s_snapshot{};
std::mutex s_wake_mutex;
std::condition_variable s_wake;
uint64_t s_wake_generation = 0;
std::atomic<bool> s_worker_idle{false};

void wake_worker() {
  std::lock_guard<std::mutex> lock(s_wake_mutex);
  ++s_wake_generation;
  s_wake.notify_one();
}

bool is_valid_temperature(int value) {
  return value >= kMinimumTemperature && value <= kMaximumTemperature;
}

bool is_valid_kernel_text(const char *text) {
  if (!text || !text[0])
    return false;
  for (const unsigned char *p = reinterpret_cast<const unsigned char *>(text);
       *p; ++p) {
    if (*p < 0x20 || *p == 0x7f)
      return false;
  }
  return true;
}

bool read_kernel_parameter(const char *name, void *out, size_t capacity,
                           size_t *size = nullptr) {
  size_t length = capacity;
  if (sysctlbyname(name, out, &length, nullptr, 0) != 0 || length == 0 ||
      length > capacity)
    return false;
  if (size)
    *size = length;
  return true;
}

std::string read_kernel_text(const char *name) {
  char text[128]{};
  size_t size = 0;
  if (!read_kernel_parameter(name, text, sizeof(text) - 1, &size))
    return {};
  std::string out(text, strnlen(text, size));
  while (!out.empty() && (out.back() == ' ' || out.back() == '\n'))
    out.pop_back();
  return is_valid_kernel_text(out.c_str()) ? out : std::string();
}

std::string read_kernel_hex(const char *name, size_t expected) {
  unsigned char bytes[64]{};
  size_t size = 0;
  if (expected > sizeof(bytes) ||
      !read_kernel_parameter(name, bytes, sizeof(bytes), &size) ||
      size != expected)
    return {};
  std::string out;
  char pair[3];
  for (size_t i = 0; i < size; ++i) {
    std::snprintf(pair, sizeof(pair), "%02X", bytes[i]);
    out += pair;
  }
  return out;
}

void read_hardware_details(Snapshot &snapshot) {
  snapshot.soc = read_kernel_text("hw.model");
  snapshot.kernel_build = read_kernel_text("kern.version");
  snapshot.idps = read_kernel_hex("machdep.idps", 16);
  snapshot.open_psid = read_kernel_hex("machdep.openpsid", 16);
  int threads = 0;
  if (read_kernel_parameter("hw.ncpu", &threads, sizeof(threads)) &&
      threads > 0 && threads <= 256)
    snapshot.cpu_threads = threads;
  uint64_t value = 0;
  if (read_kernel_parameter("machdep.tsc_freq", &value, sizeof(value)))
    snapshot.base_clock_hz = value;
  value = 0;
  if (read_kernel_parameter("vm.swap_total", &value, sizeof(value)))
    snapshot.swap_bytes = value;
  struct stat drive {};
  snapshot.disc_drive = stat("/dev/cd0", &drive) == 0;
}

void read_hardware_identity(Snapshot &snapshot) {
  char model[128]{};
  if (sceKernelGetHwModelName && sceKernelGetHwModelName(model) == 0) {
    model[sizeof(model) - 1] = '\0';
    if (is_valid_kernel_text(model)) {
      snapshot.model = model;
      snapshot.model_valid = true;
    }
  }
  char nickname[65]{};
  if (sceRegMgrGetStr(kConsoleNicknameRegistry, nickname, sizeof(nickname)) ==
      0) {
    nickname[sizeof(nickname) - 1] = '\0';
    if (is_valid_kernel_text(nickname)) {
      snapshot.system_name = nickname;
      snapshot.system_name_valid = true;
    }
  }
  char serial[128]{};
  if (sceKernelGetHwSerialNumber &&
      sceKernelGetHwSerialNumber(serial) == 0) {
    serial[sizeof(serial) - 1] = '\0';
    if (is_valid_kernel_text(serial)) {
      snapshot.serial = serial;
      snapshot.serial_valid = true;
    }
  }
  if (sceKernelGetCpuFrequency) {
    const long frequency = sceKernelGetCpuFrequency();
    if (frequency > 0) {
      snapshot.cpu_frequency_hz = static_cast<uint64_t>(frequency);
      snapshot.cpu_frequency_valid = true;
    }
  }
  read_hardware_details(snapshot);
  OrbisKernelSwVersion firmware{};
  if (Firmware::Read(firmware))
    snapshot.firmware = Firmware::Short(firmware);
}

bool read_user_partition(uint64_t &free_bytes, uint64_t &total_bytes) {
  uint64_t free_size = 0;
  uint64_t total_size = 0;
  if (!sceShellCoreUtilGetFreeSizeOfUserPartition ||
      sceShellCoreUtilGetFreeSizeOfUserPartition(&free_size, &total_size) != 0)
    return false;
  uint64_t effective = 0;
  if (sceShellCoreUtilGetEffectiveTotalSizeOfUserPartition &&
      sceShellCoreUtilGetEffectiveTotalSizeOfUserPartition(&effective) == 0 &&
      effective >= free_size)
    total_size = effective;
  if (total_size == 0 || free_size > total_size)
    return false;
  free_bytes = free_size;
  total_bytes = total_size;
  return true;
}

bool read_storage_mount(uint64_t &free_bytes, uint64_t &total_bytes) {
  struct statvfs vfs {};
  if (statvfs(kStoragePath, &vfs) != 0 || vfs.f_blocks == 0)
    return false;
  const uint64_t unit = vfs.f_frsize ? vfs.f_frsize : vfs.f_bsize;
  if (unit == 0 || vfs.f_bavail > vfs.f_blocks)
    return false;
  free_bytes = static_cast<uint64_t>(vfs.f_bavail) * unit;
  total_bytes = static_cast<uint64_t>(vfs.f_blocks) * unit;
  return true;
}

void sample_thermals(Snapshot &next) {
  int value = 0;
  next.cpu_temperature_valid =
      sceKernelGetCpuTemperature(&value) == 0 && is_valid_temperature(value);
  if (next.cpu_temperature_valid)
    next.cpu_temperature_c = value;

  value = 0;
  next.soc_temperature_valid =
      sceKernelGetSocSensorTemperature(0, &value) == 0 &&
      is_valid_temperature(value);
  if (next.soc_temperature_valid)
    next.soc_temperature_c = value;

  uint16_t raw_duty = 0;
  uint64_t chassis = 0;
  next.fan_duty_valid =
      sceKernelGetCurrentFanDuty != nullptr &&
      sceKernelGetCurrentFanDuty(&raw_duty, &chassis) == 0 &&
      raw_duty <= static_cast<uint16_t>(kFanRawMaximum);
  if (next.fan_duty_valid) {
    next.fan_duty_raw = raw_duty;
    next.fan_duty_percent =
        static_cast<float>(raw_duty) * 100.0f / kFanRawMaximum;
  }
}

void sample_memory(Snapshot &next) {
  Memory::Stats memory{};
  next.memory_valid = Memory::ReadSystem(memory) &&
                      memory.whole_system_memory;
  if (next.memory_valid) {
    next.memory_total_mb = memory.total_mb;
    next.memory_free_mb = memory.free_mb;
    next.memory_used_mb = memory.used_mb;
    next.memory_used_percent =
        static_cast<float>(next.memory_used_mb) * 100.0f /
        static_cast<float>(memory.total_mb);
  }
}

void sample_storage(Snapshot &next) {
  uint64_t free_bytes = 0;
  uint64_t total_bytes = 0;
  if (!read_user_partition(free_bytes, total_bytes))
    read_storage_mount(free_bytes, total_bytes);
  if (total_bytes > 0 && free_bytes <= total_bytes) {
    next.storage_valid = true;
    next.storage_total_bytes = total_bytes;
    next.storage_free_bytes = free_bytes;
    next.storage_used_bytes = total_bytes - free_bytes;
    next.storage_used_percent =
        static_cast<float>(static_cast<double>(next.storage_used_bytes) *
                           100.0 / static_cast<double>(total_bytes));
  }
}

void sample_uptime(Snapshot &next) {
  timespec uptime{};
  if (clock_gettime(CLOCK_UPTIME_PRECISE, &uptime) == 0 ||
      clock_gettime(CLOCK_MONOTONIC, &uptime) == 0) {
    next.uptime_valid = true;
    next.uptime_seconds = static_cast<uint64_t>(uptime.tv_sec);
  }
}

bool read_routed_ip(char *ip, size_t size) {
  const int fd = socket(AF_INET, SOCK_DGRAM, 0);
  if (fd < 0)
    return false;
  sockaddr_in remote{};
  remote.sin_family = AF_INET;
  remote.sin_port = htons(53);
  remote.sin_addr.s_addr = htonl(0x01010101u);
  sockaddr_in local{};
  socklen_t length = sizeof(local);
  const bool found =
      connect(fd, reinterpret_cast<sockaddr *>(&remote), sizeof(remote)) == 0 &&
      getsockname(fd, reinterpret_cast<sockaddr *>(&local), &length) == 0 &&
      local.sin_addr.s_addr != 0;
  if (found) {
    const uint32_t address = ntohl(local.sin_addr.s_addr);
    std::snprintf(ip, size, "%u.%u.%u.%u", address >> 24,
                  (address >> 16) & 0xff, (address >> 8) & 0xff,
                  address & 0xff);
  }
  close(fd);
  return found;
}

void sample_local_ip(Snapshot &next) {
  char ip[64]{};
  const bool have_ip =
      (aniketos_net_get_ip_address(ip, sizeof(ip)) == 0 && ip[0] &&
       std::strcmp(ip, "0.0.0.0") != 0) ||
      read_routed_ip(ip, sizeof(ip));
  next.local_ip_valid = have_ip;
  next.local_ip = have_ip ? ip : "";
}

void sample_system_name(Snapshot &next) {
  char nickname[65]{};
  if (sceRegMgrGetStr(kConsoleNicknameRegistry, nickname, sizeof(nickname)) ==
      0) {
    nickname[sizeof(nickname) - 1] = '\0';
    if (is_valid_kernel_text(nickname)) {
      next.system_name = nickname;
      next.system_name_valid = true;
    }
  }
}

void sample(Snapshot &next, float fps) {
  sample_thermals(next);
  sample_system_name(next);
  sample_memory(next);
  sample_storage(next);
  sample_uptime(next);
  sample_local_ip(next);
  next.shell_fps = fps;
  next.shell_fps_valid = std::isfinite(fps) && fps > 0.0f && fps < 240.0f;
  next.sampled_at_ms = AniketosUI::MonotonicMs();
}

void *worker(void *) {
  Snapshot initial;
  {
    std::lock_guard<std::mutex> lock(s_snapshot_mutex);
    initial = s_snapshot;
  }

  uint64_t previous_frames = s_frame_count.load(std::memory_order_acquire);
  uint64_t previous_ms = AniketosUI::MonotonicMs();
  uint64_t reads_seen = 0;
  bool idle = false;
  for (;;) {
    {
      std::unique_lock<std::mutex> lock(s_wake_mutex);
      const uint64_t generation = s_wake_generation;
      const uint64_t period_ms =
          s_live_view.load(std::memory_order_acquire) ||
                  AniketosUI::MonotonicMs() < s_remote_until_ms.load()
              ? kLivePeriodMs
              : static_cast<uint64_t>(
                    s_refresh_seconds.load(std::memory_order_acquire)) *
                    1000;
      const auto woken = [&] {
        return s_wake_generation != generation ||
               (idle && s_snapshot_reads.load() != reads_seen);
      };
      s_worker_idle.store(idle);
      if (idle)
        s_wake.wait(lock, woken);
      else
        s_wake.wait_for(lock, std::chrono::milliseconds(period_ms), woken);
      s_worker_idle.store(false);
    }

    const uint64_t now_ms = AniketosUI::MonotonicMs();
    const uint64_t frames = s_frame_count.load(std::memory_order_acquire);
    const uint64_t elapsed = now_ms - previous_ms;
    const float fps = elapsed ? static_cast<float>(frames - previous_frames) *
                                   1000.0f / static_cast<float>(elapsed)
                              : 0.0f;
    previous_frames = frames;
    previous_ms = now_ms;
    const bool live = s_live_view.load(std::memory_order_acquire) ||
                      now_ms < s_remote_until_ms.load(std::memory_order_acquire);
    const uint64_t reads = s_snapshot_reads.load(std::memory_order_acquire);
    idle = reads == reads_seen && !live;
    reads_seen = reads;
    if (idle)
      continue;

    Snapshot next = initial;
    sample(next, fps);
    {
      std::lock_guard<std::mutex> lock(s_snapshot_mutex);
      s_snapshot = next;
    }
    s_sampled_at_ms.store(next.sampled_at_ms, std::memory_order_release);
  }
}

}

bool Start() {
  std::lock_guard<std::mutex> lock(s_start_mutex);
  if (s_started.load(std::memory_order_acquire))
    return true;
  namespace Diag = X5Guard::Diag;
  Diag::Scope scope("Telemetry");
  Diag::Note(Diag::Kind::Symbol, "libkernel_sys:sceKernelGetHwModelName",
             sceKernelGetHwModelName != nullptr);
  Diag::Note(Diag::Kind::Symbol, "libkernel_sys:sceKernelGetHwSerialNumber",
             sceKernelGetHwSerialNumber != nullptr);
  Diag::Note(Diag::Kind::Symbol, "libkernel_sys:sceKernelGetCpuFrequency",
             sceKernelGetCpuFrequency != nullptr);
  Diag::Note(Diag::Kind::Symbol, "libkernel_sys:sceKernelGetCurrentFanDuty",
             sceKernelGetCurrentFanDuty != nullptr);
  Diag::Note(Diag::Kind::Symbol,
             "libSceSystemService:sceShellCoreUtilGetFreeSizeOfUserPartition",
             sceShellCoreUtilGetFreeSizeOfUserPartition != nullptr);
  Diag::Note(Diag::Kind::Symbol,
             "libSceSystemService:"
             "sceShellCoreUtilGetEffectiveTotalSizeOfUserPartition",
             sceShellCoreUtilGetEffectiveTotalSizeOfUserPartition != nullptr);
  Snapshot initial{};
  read_hardware_identity(initial);
  {
    std::lock_guard<std::mutex> lock(s_snapshot_mutex);
    s_snapshot = initial;
  }
  pthread_t thread{};
  if (pthread_create(&thread, nullptr, worker, nullptr) != 0) {
    Diag::FeatureOff("Telemetry", "worker thread not created (pthread_create)");
    return false;
  }
  pthread_detach(thread);
  s_started.store(true, std::memory_order_release);
  return true;
}

void ReportShellFrame() {
  s_frame_count.fetch_add(1, std::memory_order_relaxed);
}

void SetLiveView(bool live) {
  if (s_live_view.exchange(live, std::memory_order_acq_rel) != live)
    wake_worker();
}

void KeepRemoteLive() {
  const uint64_t now = AniketosUI::MonotonicMs();
  if (s_remote_until_ms.exchange(now + kRemoteLiveMs) <= now)
    wake_worker();
}

void SetRefreshSeconds(int seconds) {
  if (seconds < kMinimumRefreshSeconds)
    seconds = kMinimumRefreshSeconds;
  if (seconds > kMaximumRefreshSeconds)
    seconds = kMaximumRefreshSeconds;
  if (s_refresh_seconds.exchange(seconds, std::memory_order_acq_rel) != seconds)
    wake_worker();
}

Snapshot GetSnapshot() {
  s_snapshot_reads.fetch_add(1);
  if (s_worker_idle.exchange(false)) {
    std::lock_guard<std::mutex> lock(s_wake_mutex);
    s_wake.notify_one();
  }
  std::lock_guard<std::mutex> lock(s_snapshot_mutex);
  return s_snapshot;
}

uint64_t SampledAtMs() {
  return s_sampled_at_ms.load(std::memory_order_acquire);
}

}
