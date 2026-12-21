/* Copyright (C) 2026 OnionHEN / LightningMods

This program is free software; you can redistribute it and/or modify it
under the terms of the GNU General Public License as published by the
Free Software Foundation; either version 3, or (at your option) any
later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program; see the file COPYING. If not, see
<http://www.gnu.org/licenses/>.  */

#include "daemon_ops.hpp"
#include "globalconf.hpp"

#include <aniketos/fps_agc.hpp>
#include <aniketos/fps_bc.hpp>
#include <aniketos/fps_dce.hpp>
#include <aniketos/fps_formula.hpp>
#include <aniketos/fps_publish.hpp>
#include <aniketos/proc_query.h>
#include <aniketos/settings.hpp>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <time.h>
#include <unistd.h>

namespace {

constexpr useconds_t kSampleIntervalUs = 33333;
constexpr unsigned int kIdleSleepSec = 1;
constexpr uint64_t kRefreshIntervalNs = 1000000000ULL;
constexpr uint64_t kVsyncStaleNs = 2000000000ULL;
constexpr uint64_t kTitleRecheckNs = 500000000ULL;
constexpr uint64_t kBcInstallRetryNs = 500000000ULL;
constexpr int kBcDeadTicks = 15;
constexpr int kVsyncReadAttempts = 4;
constexpr unsigned int kCalibrationSamples = 100;
constexpr float kCalibrationScanoutMin = 25.0f;
constexpr double kCalibrationRatioMin = 0.5;
constexpr double kCalibrationRatioMax = 200.0;

struct CounterState {
  uint64_t last_count = 0;
  double last_time_sec = 0.0;
  bool has_baseline = false;
};

struct CalibrationState {
  double ratio_sum = 0.0;
  unsigned int samples = 0;
  bool ready = false;
  bool multipass = false;

  void reset() { *this = {}; }

  void update(float render_fps, float scanout_fps) {
    if (ready || render_fps < aniketos::fps::kFpsMin ||
        !(scanout_fps >= kCalibrationScanoutMin) ||
        scanout_fps > aniketos::fps::kFpsMax)
      return;
    const double ratio = static_cast<double>(render_fps) /
                         static_cast<double>(scanout_fps);
    if (!(ratio >= kCalibrationRatioMin && ratio <= kCalibrationRatioMax))
      return;
    ratio_sum += ratio;
    if (++samples < kCalibrationSamples)
      return;
    const double average_ratio = ratio_sum / static_cast<double>(samples);
    multipass = average_ratio > aniketos::fps::kMultiPassRatio;
    ready = true;
  }
};

struct VsyncBus {
  std::atomic<uint32_t> seq{0};
  std::atomic<uint32_t> fps_bits{0};
  std::atomic<uint64_t> title_hash{0};
  std::atomic<uint64_t> timestamp_ns{0};
  std::atomic<uint8_t> valid{0};
};

VsyncBus g_vsync_bus;

double monotonic_seconds() {
  struct timespec ts {};
  if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0)
    return 0.0;
  return static_cast<double>(ts.tv_sec) +
         static_cast<double>(ts.tv_nsec) * 1e-9;
}

uint64_t monotonic_nanoseconds() {
  struct timespec ts {};
  if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0)
    return 0;
  return static_cast<uint64_t>(ts.tv_sec) * 1000000000ULL +
         static_cast<uint64_t>(ts.tv_nsec);
}

struct RunningTitle {
  uint64_t checked_ns = 0;
  bool found = false;
  std::string tid;
};

const RunningTitle &running_title(RunningTitle &cache) {
  const uint64_t now = monotonic_nanoseconds();
  if (cache.checked_ns == 0 || now < cache.checked_ns ||
      now - cache.checked_ns >= kTitleRecheckNs) {
    int app_id = 0;
    cache.found = Get_Running_App_TID(cache.tid, app_id);
    cache.checked_ns = now;
  }
  return cache;
}

bool interval_due(uint64_t now_ns, uint64_t &last_ns, uint64_t interval_ns) {
  if (now_ns == 0)
    return false;
  if (last_ns != 0 && now_ns >= last_ns && now_ns - last_ns < interval_ns)
    return false;
  last_ns = now_ns;
  return true;
}

uint64_t hash_title_id(const char *tid) {
  if (!tid)
    return 0;
  uint64_t hash = 14695981039346656037ULL;
  for (const unsigned char *p = reinterpret_cast<const unsigned char *>(tid);
       *p != 0; ++p) {
    hash ^= static_cast<uint64_t>(*p);
    hash *= 1099511628211ULL;
  }
  return hash;
}

static_assert(sizeof(float) == sizeof(uint32_t), "float must be 32-bit");

uint32_t float_to_bits(float value) {
  uint32_t bits = 0;
  std::memcpy(&bits, &value, sizeof(bits));
  return bits;
}

float bits_to_float(uint32_t bits) {
  float value = 0.f;
  std::memcpy(&value, &bits, sizeof(value));
  return value;
}

template <std::size_t N>
void copy_title_id(char (&dst)[N], const char *tid) {
  const std::size_t len = std::strlen(tid);
  const std::size_t copy_len = len < N - 1 ? len : N - 1;
  std::memcpy(dst, tid, copy_len);
  dst[copy_len] = '\0';
}

void publish_vsync_state(bool valid, const char *tid, float fps) {
  const uint32_t seq = g_vsync_bus.seq.load(std::memory_order_relaxed);
  g_vsync_bus.seq.store(seq + 1u, std::memory_order_relaxed);
  std::atomic_thread_fence(std::memory_order_release);
  g_vsync_bus.fps_bits.store(float_to_bits(fps), std::memory_order_relaxed);
  g_vsync_bus.title_hash.store(hash_title_id(tid), std::memory_order_relaxed);
  g_vsync_bus.timestamp_ns.store(monotonic_nanoseconds(),
                                 std::memory_order_relaxed);
  g_vsync_bus.valid.store(valid ? 1 : 0, std::memory_order_relaxed);
  g_vsync_bus.seq.store(seq + 2u, std::memory_order_release);
}

void clear_vsync_state() { publish_vsync_state(false, nullptr, 0.f); }

bool read_vsync_fps(const char *tid, float &fps_out) {
  if (!tid)
    return false;

  const uint64_t wanted_title = hash_title_id(tid);
  for (int attempt = 0; attempt < kVsyncReadAttempts; ++attempt) {
    const uint32_t seq1 = g_vsync_bus.seq.load(std::memory_order_acquire);
    if (seq1 & 1u)
      continue;
    const uint32_t fps_bits =
        g_vsync_bus.fps_bits.load(std::memory_order_relaxed);
    const uint64_t sample_title =
        g_vsync_bus.title_hash.load(std::memory_order_relaxed);
    const uint64_t timestamp =
        g_vsync_bus.timestamp_ns.load(std::memory_order_relaxed);
    const bool valid = g_vsync_bus.valid.load(std::memory_order_relaxed) != 0;
    std::atomic_thread_fence(std::memory_order_acquire);
    const uint32_t seq2 = g_vsync_bus.seq.load(std::memory_order_relaxed);
    if (seq1 != seq2)
      continue;
    if (!valid || sample_title != wanted_title)
      return false;
    const uint64_t now = monotonic_nanoseconds();
    if (timestamp == 0 || now == 0 || now < timestamp ||
        now - timestamp > kVsyncStaleNs)
      return false;
    const float fps = bits_to_float(fps_bits);
    if (!(fps >= aniketos::fps::kFpsMin && fps <= aniketos::fps::kFpsMax))
      return false;
    fps_out = fps;
    return true;
  }
  return false;
}

bool measure_counter_hz(CounterState &state, uint64_t count, float &hz_out) {
  const double now = monotonic_seconds();
  if (now <= 0.0)
    return false;
  if (!state.has_baseline) {
    state.last_count = count;
    state.last_time_sec = now;
    state.has_baseline = true;
    return false;
  }
  if (now <= state.last_time_sec || count <= state.last_count) {
    state.last_count = count;
    state.last_time_sec = now;
    return false;
  }
  const double dt = now - state.last_time_sec;
  const uint64_t delta = count - state.last_count;
  state.last_count = count;
  state.last_time_sec = now;
  const double hz = aniketos::fps::hz_from_delta(delta, dt);
  if (hz <= 0.0)
    return false;
  hz_out = static_cast<float>(hz);
  return true;
}

void publish_invalid_sample(int pid, const char *tid) {
  AniketosFpsSample sample{};
  sample.pid = pid;
  sample.unix_ns = aniketos_fps_realtime_ns();
  if (tid)
    copy_title_id(sample.title_id, tid);
  aniketos::fps::publish(sample);
}

struct RenderSamplerState {
  aniketos::fps::AgcSources agc;
  aniketos::fps::BcGnmHook bc_hook;
  CounterState bc_counter;
  CounterState ring_counter;
  CounterState global_counter;
  CalibrationState calibration;
  uint64_t last_bc_install_ns = 0;
  int bc_dead_ticks = 0;
  float fps_window[aniketos::fps::kWindow] {};
  int window_count = 0;
  int window_next = 0;
  int dead_ticks = 0;
  bool bc_valid_published = false;
  pid_t cached_pid = -1;
  std::string cached_tid;

  void reset_measurements() {
    bc_counter = {};
    ring_counter = {};
    global_counter = {};
    calibration.reset();
    bc_dead_ticks = 0;
    window_count = 0;
    window_next = 0;
    dead_ticks = 0;
    bc_valid_published = false;
  }

  void reset_target() {
    reset_measurements();
    agc.reset();
    bc_hook.reset();
    last_bc_install_ns = 0;
    cached_pid = -1;
    cached_tid.clear();
  }
};

}

void *vsync_fps_sampler_thread(void *) noexcept {
  aniketos::fps::DceSource dce;
  CounterState scanout_counter;
  std::string cached_tid;
  RunningTitle title;

  while (!g_stack_shutting_down.load(std::memory_order_acquire)) {
    const aniketos::Settings cfg = g_settings.snapshot();
    const bool enabled = cfg.overlay_enabled && cfg.overlay_fps;
    if (!enabled) {
      cached_tid.clear();
      scanout_counter = {};
      clear_vsync_state();
      title = {};
      sleep(kIdleSleepSec);
      continue;
    }

    const RunningTitle &running = running_title(title);
    if (!running.found) {
      cached_tid.clear();
      scanout_counter = {};
      clear_vsync_state();
      sleep(kIdleSleepSec);
      continue;
    }
    const std::string &tid = running.tid;

    if (tid != cached_tid) {
      scanout_counter = {};
      clear_vsync_state();
      cached_tid = tid;
    }

    if (aniketos::fps::is_ps4_bc_title(tid.c_str())) {
      clear_vsync_state();
      sleep(kIdleSleepSec);
      continue;
    }

    uint64_t count = 0;
    float hz = 0.f;
    if (dce.sample(&count) && measure_counter_hz(scanout_counter, count, hz))
      publish_vsync_state(true, tid.c_str(), hz);

    usleep(kSampleIntervalUs);
  }

  clear_vsync_state();
  return nullptr;
}

void *fps_sampler_thread(void *) noexcept {
  RenderSamplerState state;
  uint64_t last_pid_check_ns = 0;
  uint64_t last_cfg_check_ns = 0;
  RunningTitle title;

  (void)aniketos::fps::publish_open();

  while (!g_stack_shutting_down.load(std::memory_order_acquire)) {
    const uint64_t now_ns = monotonic_nanoseconds();
    if (interval_due(now_ns, last_cfg_check_ns, kRefreshIntervalNs))
      (void)LoadSettings(false);
    const aniketos::Settings cfg = g_settings.snapshot();
    const bool enabled = cfg.overlay_enabled && cfg.overlay_fps;
    if (!enabled) {
      state.reset_measurements();
      publish_invalid_sample(-1, nullptr);
      title = {};
      sleep(kIdleSleepSec);
      continue;
    }

    const RunningTitle &running = running_title(title);
    if (!running.found) {
      const bool cached_alive =
          state.cached_pid > 0 && aniketos_proc_is_alive(state.cached_pid);
      if (cached_alive)
        state.reset_measurements();
      else
        state.reset_target();
      publish_invalid_sample(-1, nullptr);
      sleep(kIdleSleepSec);
      continue;
    }
    const std::string &tid = running.tid;

    const bool cached_alive =
        state.cached_pid > 0 && aniketos_proc_is_alive(state.cached_pid);
    const bool pid_refresh_due =
        interval_due(now_ns, last_pid_check_ns, kRefreshIntervalNs);
    if (state.cached_pid <= 0 || !cached_alive || tid != state.cached_tid ||
        pid_refresh_due) {
      const pid_t old_pid = state.cached_pid;
      const pid_t pid = aniketos_find_pid_ex("", false, true);
      last_pid_check_ns = now_ns;
      const bool target_lost = old_pid > 0 && !cached_alive;
      if (target_lost || pid != state.cached_pid || tid != state.cached_tid)
        state.reset_target();
      state.cached_pid = pid;
      state.cached_tid = tid;
    }

    if (state.cached_pid <= 0) {
      publish_invalid_sample(-1, nullptr);
      usleep(kSampleIntervalUs);
      continue;
    }

    if (aniketos::fps::is_ps4_bc_title(tid.c_str())) {
      float bc_hz = 0.f;
      uint64_t bc_count = 0;
      if (!state.bc_hook.installed() &&
          interval_due(monotonic_nanoseconds(), state.last_bc_install_ns,
                       kBcInstallRetryNs))
        (void)state.bc_hook.install(state.cached_pid);

      bool bc_ok = false;
      if (state.bc_hook.installed() && state.bc_hook.sample(&bc_count))
        bc_ok = measure_counter_hz(state.bc_counter, bc_count, bc_hz);

      if (bc_ok) {
        state.bc_dead_ticks = 0;
        state.fps_window[state.window_next] = bc_hz;
        state.window_next = (state.window_next + 1) % aniketos::fps::kWindow;
        if (state.window_count < aniketos::fps::kWindow)
          ++state.window_count;
        AniketosFpsSample bc_sample{};
        bc_sample.pid = static_cast<int>(state.cached_pid);
        bc_sample.valid = 1;
        bc_sample.source = ANIKETOS_FPS_SRC_BC;
        bc_sample.fps =
            aniketos::fps::rolling_mean(state.fps_window, state.window_count);
        bc_sample.unix_ns = aniketos_fps_realtime_ns();
        copy_title_id(bc_sample.title_id, tid.c_str());
        aniketos::fps::publish(bc_sample);
        state.bc_valid_published = true;
      } else if (state.bc_valid_published) {
        ++state.bc_dead_ticks;
        if (state.bc_dead_ticks >= kBcDeadTicks) {
          state.bc_valid_published = false;
          publish_invalid_sample(static_cast<int>(state.cached_pid), tid.c_str());
        }
      } else {
        publish_invalid_sample(static_cast<int>(state.cached_pid), tid.c_str());
      }
      usleep(kSampleIntervalUs);
      continue;
    }

    aniketos::fps::HybridIn hybrid_in;
    hybrid_in.dead_ticks = state.dead_ticks;
    uint64_t ring_count = 0;
    uint64_t global_count = 0;
    float ring_hz = 0.f;
    float global_hz = 0.f;
    if (aniketos::fps::is_ps5_native_title(tid.c_str())) {
      if (state.agc.sample_ring(state.cached_pid, &ring_count) &&
          measure_counter_hz(state.ring_counter, ring_count, ring_hz)) {
        hybrid_in.ring_ok = true;
        hybrid_in.ring = ring_hz;
      }
      if (state.agc.sample_global(state.cached_pid, &global_count) &&
          measure_counter_hz(state.global_counter, global_count, global_hz)) {
        hybrid_in.global_ok = true;
        hybrid_in.global = global_hz;
      }
    }

    float vsync_fps = 0.f;
    const bool have_vsync = read_vsync_fps(tid.c_str(), vsync_fps);
    const bool render_live = hybrid_in.ring_ok || hybrid_in.global_ok;
    if (have_vsync) {
      hybrid_in.scanout_ok = true;
      hybrid_in.scanout = vsync_fps;
      if (render_live) {
        const float render_fps =
            hybrid_in.ring_ok ? hybrid_in.ring : hybrid_in.global;
        state.calibration.update(render_fps, vsync_fps);
      }
    }
    hybrid_in.calibration_ready = state.calibration.ready;
    hybrid_in.multipass = state.calibration.multipass;

    aniketos::fps::HybridOut hybrid_out =
        aniketos::fps::compose(hybrid_in);
    if (have_vsync && (!render_live || !hybrid_out.valid)) {
      hybrid_out.valid = true;
      hybrid_out.fps = vsync_fps;
      hybrid_out.source = ANIKETOS_FPS_SRC_SCANOUT;
      hybrid_out.dead_ticks = 0;
    }
    state.dead_ticks = hybrid_out.dead_ticks;
    if (hybrid_out.valid) {
      state.fps_window[state.window_next] = hybrid_out.fps;
      state.window_next = (state.window_next + 1) % aniketos::fps::kWindow;
      if (state.window_count < aniketos::fps::kWindow)
        ++state.window_count;
      hybrid_out.fps =
          aniketos::fps::rolling_mean(state.fps_window, state.window_count);
    }

    AniketosFpsSample fps_sample{};
    fps_sample.pid = static_cast<int>(state.cached_pid);
    fps_sample.valid = hybrid_out.valid ? 1 : 0;
    fps_sample.source = hybrid_out.source;
    fps_sample.fps = hybrid_out.valid ? hybrid_out.fps : 0.f;
    fps_sample.unix_ns = aniketos_fps_realtime_ns();
    copy_title_id(fps_sample.title_id, tid.c_str());
    aniketos::fps::publish(fps_sample);

    usleep(kSampleIntervalUs);
  }

  aniketos::fps::publish_close();
  return nullptr;
}
