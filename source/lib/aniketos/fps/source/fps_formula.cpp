/* Copyright (C) 2026 OnionHEN / LightningMods */
#include <aniketos/fps_formula.hpp>
#include <aniketos/fps_sample.h>

#include <cstring>

namespace aniketos {
namespace fps {

double hz_from_delta(uint64_t dcount, double dt_sec) {
  if (dcount == 0 || !(dt_sec > 0.0))
    return 0.0;
  const double hz = static_cast<double>(dcount) / dt_sec;
  if (hz < static_cast<double>(kFpsMin) ||
      hz > static_cast<double>(kRawFpsMax))
    return 0.0;
  return hz;
}

float rolling_mean(const float *samples, int n) {
  if (!samples || n <= 0)
    return 0.f;
  double sum = 0.0;
  for (int i = 0; i < n; ++i)
    sum += static_cast<double>(samples[i]);
  return static_cast<float>(sum / static_cast<double>(n));
}

HybridOut compose(const HybridIn &in) {
  HybridOut out;
  out.dead_ticks = in.dead_ticks;
  const bool has_scanout = in.scanout_ok && in.scanout >= kFpsMin &&
                           in.scanout <= kFpsMax;
  const bool has_ring = in.ring_ok && in.ring >= kFpsMin;
  const bool has_global = in.global_ok && in.global >= kFpsMin;
  if (!has_scanout && !has_ring && !has_global) {
    out.dead_ticks = in.dead_ticks + 1;
    return out;
  }

  const bool has_render = has_ring || has_global;

  float display_fps = 0.f;
  uint8_t source = 0;
  if (has_scanout)
    source |= ANIKETOS_FPS_SRC_SCANOUT;
  if (has_ring)
    source |= ANIKETOS_FPS_SRC_RING;
  if (has_global)
    source |= ANIKETOS_FPS_SRC_GLOBAL;

  if (in.calibration_ready && in.multipass && has_scanout && has_render) {
    display_fps = in.scanout;
    source |= ANIKETOS_FPS_SRC_MULTIPASS;
  } else if (has_render) {
    display_fps = has_ring ? in.ring : in.global;
    if (has_scanout)
      source |= ANIKETOS_FPS_SRC_HYBRID;
  } else {
    display_fps = in.scanout;
  }

  if (display_fps < kFpsMin || display_fps > kFpsMax) {
    out.dead_ticks = in.dead_ticks + 1;
    return out;
  }
  if (out.dead_ticks >= kDeadTicks)
    return out;

  out.dead_ticks = 0;
  out.valid = true;
  out.fps = display_fps;
  out.source = source;
  return out;
}

bool is_ps5_native_title(const char *title_id) {
  if (!title_id)
    return false;
  return std::strncmp(title_id, "PPSA", 4) == 0 ||
         std::strncmp(title_id, "PPSB", 4) == 0;
}

bool is_ps4_bc_title(const char *title_id) {
  if (!title_id)
    return false;
  static const char *const kPs4Prefixes[] = {"CUSA", "PCAS", "PCJS", "PCKS",
                                             "CUHJ"};
  for (const char *prefix : kPs4Prefixes) {
    if (std::strncmp(title_id, prefix, 4) == 0)
      return true;
  }
  return false;
}

}
}
