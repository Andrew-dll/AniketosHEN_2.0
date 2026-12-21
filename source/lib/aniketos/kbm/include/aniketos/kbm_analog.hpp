#pragma once

#include <aniketos/kbm_types.hpp>

namespace aniketos::kbm::analog {

float Clamp(float x, float lo, float hi);
float RampStep(float level, bool on, const Ramp &ramp, float dt_ms);
float RampShape(float level, const Ramp &ramp);

void ClampCircle(float *x, float *y);
uint8_t Quantise(float deflection, float *error);

class MouseStick {
public:
  static constexpr float kSensBase = 0.06f;
  static constexpr float kCarryCapMs = 150.f;

  void Reset();
  void Push(uint64_t now_us, uint32_t dt_us, int32_t dx, int32_t dy);
  void Velocity(uint64_t now_us, uint16_t window_ms, float *vx,
                float *vy) const;
  bool Evaluate(const MouseParams &params, uint64_t now_us, float dt_ms,
                int32_t dx, int32_t dy, float scale, float *x, float *y);

private:
  struct Motion {
    uint64_t end_us;
    uint32_t dt_us;
    int32_t dx, dy;
  };
  static constexpr int kRing = 256;
  static constexpr uint32_t kMergeUs = 1000;
  Motion ring_[kRing];
  int head_ = 0, count_ = 0;
  uint64_t last_motion_us_ = 0;
  float carry_ = 0.f, carry_x_ = 0.f, carry_y_ = 0.f;
  float px_ = 0.f, py_ = 0.f;
};

}
