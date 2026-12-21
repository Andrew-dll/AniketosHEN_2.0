#include <aniketos/kbm_analog.hpp>

namespace aniketos::kbm::analog {
namespace {

uint32_t Bits(float value) {
  uint32_t bits;
  __builtin_memcpy(&bits, &value, sizeof(bits));
  return bits;
}

float FromBits(uint32_t bits) {
  float value;
  __builtin_memcpy(&value, &bits, sizeof(value));
  return value;
}

bool IsFinite(float x) { return (Bits(x) & 0x7f800000u) != 0x7f800000u; }

float Log2(float x) {
  const uint32_t bits = Bits(x);
  int exponent = int((bits >> 23) & 0xff);
  uint32_t mantissa = bits & 0x007fffffu;
  if (exponent == 0) {
    exponent = 1;
    while ((mantissa & 0x00800000u) == 0) {
      mantissa <<= 1;
      --exponent;
    }
    mantissa &= 0x007fffffu;
  }
  const float m = FromBits(mantissa | 0x3f800000u);
  const float s = (m - 1.f) / (m + 1.f);
  const float s2 = s * s;
  const float series =
      s * (1.f +
           s2 * (1.f / 3 + s2 * (1.f / 5 + s2 * (1.f / 7 + s2 * (1.f / 9)))));
  return float(exponent - 127) + series * 2.885390081777927f;
}

float Exp2(float y) {
  if (!(y >= -126.f)) return 0.f;
  if (y > 127.f) y = 127.f;
  int exponent = int(y);
  if (float(exponent) > y) --exponent;
  const float fraction = (y - float(exponent)) * 0.6931471805599453f;
  float term = 1.f;
  float sum = 1.f;
  for (int k = 1; k <= 8; ++k) {
    term *= fraction / float(k);
    sum += term;
  }
  return sum * FromBits(uint32_t(exponent + 127) << 23);
}

float Finite(float x) { return IsFinite(x) ? x : 0.f; }

float Pow(float base, float exponent) {
  if (!(base > 0.f) || !IsFinite(base) || !IsFinite(exponent)) return 0.f;
  if (base == 1.f || exponent == 0.f) return 1.f;
  if (exponent == 1.f) return base;
  return Exp2(exponent * Log2(base));
}

float Sqrt(float x) {
  if (!(x > 0.f) || !IsFinite(x)) return 0.f;
  float r = Exp2(0.5f * Log2(x));
  r = 0.5f * (r + x / r);
  return 0.5f * (r + x / r);
}

void CompensateDeadzone(const MouseParams &params, float dir_x, float dir_y,
                        float magnitude, float *x, float *y) {
  const float dz = Clamp(params.deadzone_x1000 / 1000.f, 0.f, 0.5f);
  const float outer =
      params.outer_x1000 ? Clamp(params.outer_x1000 / 1000.f, dz, 1.f) : 1.f;
  magnitude = Clamp(magnitude, 0.f, 1.f);
  if (magnitude <= 0.f) {
    *x = 0.f;
    *y = 0.f;
    return;
  }
  if (params.deadzone_shape == DeadzoneShape::Square) {
    float components[2] = {dir_x * magnitude, dir_y * magnitude};
    for (float &component : components) {
      const float part = component < 0.f ? -component : component;
      if (part > 0.5f / 127.f) {
        const float sign = component < 0.f ? -1.f : 1.f;
        component = sign * (dz + (outer - dz) * part);
      } else {
        component = 0.f;
      }
    }
    *x = components[0];
    *y = components[1];
    return;
  }
  const float radius = dz + (outer - dz) * magnitude;
  *x = dir_x * radius;
  *y = dir_y * radius;
}

}

float Clamp(float x, float lo, float hi) {
  if (!(x >= lo)) return lo;
  return x > hi ? hi : x;
}

float RampStep(float level, bool on, const Ramp &ramp, float dt_ms) {
  level = Clamp(level, 0.f, 1.f);
  if (on)
    level = ramp.rise_ms ? level + dt_ms / float(ramp.rise_ms) : 1.f;
  else
    level = ramp.fall_ms ? level - dt_ms / float(ramp.fall_ms) : 0.f;
  return Clamp(level, 0.f, 1.f);
}

float RampShape(float level, const Ramp &ramp) {
  if (!(level > 0.f)) return 0.f;
  if (level >= 1.f) return 1.f;
  const float curve =
      ramp.curve_x100 ? Clamp(ramp.curve_x100 / 100.f, 0.1f, 10.f) : 1.f;
  return Clamp(Pow(level, curve), 0.f, 1.f);
}

void ClampCircle(float *x, float *y) {
  const float xv = Finite(*x);
  const float yv = Finite(*y);
  *x = xv;
  *y = yv;
  const float r2 = xv * xv + yv * yv;
  if (!(r2 > 1.f)) return;
  if (IsFinite(r2)) {
    const float r = Sqrt(r2);
    *x = xv / r;
    *y = yv / r;
    return;
  }
  const float ax = xv < 0.f ? -xv : xv;
  const float ay = yv < 0.f ? -yv : yv;
  const float largest = ax > ay ? ax : ay;
  const float nx = xv / largest;
  const float ny = yv / largest;
  const float r = Sqrt(nx * nx + ny * ny);
  *x = nx / r;
  *y = ny / r;
}

uint8_t Quantise(float deflection, float *error) {
  float value = 128.f + Clamp(deflection, -1.f, 1.f) * 127.f;
  if (error) value += Clamp(*error, -1.f, 1.f);
  int byte = int(value + 0.5f);
  byte = byte < 0 ? 0 : byte > 255 ? 255 : byte;
  if (error) *error = Clamp(value - float(byte), -1.f, 1.f);
  return uint8_t(byte);
}

void MouseStick::Reset() {
  head_ = 0;
  count_ = 0;
  last_motion_us_ = 0;
  carry_ = 0.f;
  carry_x_ = 0.f;
  carry_y_ = 0.f;
  px_ = 0.f;
  py_ = 0.f;
}

void MouseStick::Push(uint64_t now_us, uint32_t dt_us, int32_t dx, int32_t dy) {
  if (dx == 0 && dy == 0) return;
  if (count_ > 0) {
    Motion &last = ring_[(head_ - 1 + kRing) % kRing];
    const uint64_t start = last.end_us - last.dt_us;
    if (now_us - start < kMergeUs) {
      last.dx += dx;
      last.dy += dy;
      last.dt_us = uint32_t(now_us - start);
      last.end_us = now_us;
      last_motion_us_ = now_us;
      return;
    }
  }
  ring_[head_] = {now_us, dt_us ? dt_us : 1u, dx, dy};
  head_ = (head_ + 1) % kRing;
  if (count_ < kRing) ++count_;
  last_motion_us_ = now_us;
}

void MouseStick::Velocity(uint64_t now_us, uint16_t window_ms, float *vx,
                          float *vy) const {
  const int clamped_window =
      window_ms < 4 ? 4 : window_ms > 100 ? 100 : window_ms;
  const int64_t window_us = int64_t(clamped_window) * 1000;
  const int64_t now = int64_t(now_us);
  const int64_t from = now - window_us;
  float sum_x = 0.f;
  float sum_y = 0.f;
  for (int n = 0; n < count_; ++n) {
    const Motion &motion = ring_[(head_ - 1 - n + kRing) % kRing];
    const int64_t end =
        int64_t(motion.end_us) < now ? int64_t(motion.end_us) : now;
    if (end <= from) break;
    const int64_t start = int64_t(motion.end_us) - int64_t(motion.dt_us);
    const int64_t overlap = end - (start > from ? start : from);
    const float share = float(overlap) / float(motion.dt_us);
    sum_x += float(motion.dx) * share;
    sum_y += float(motion.dy) * share;
  }
  *vx = Finite(sum_x * 1000.f / float(window_us));
  *vy = Finite(sum_y * 1000.f / float(window_us));
}

bool MouseStick::Evaluate(const MouseParams &params, uint64_t now_us,
                          float dt_ms, int32_t dx, int32_t dy, float scale,
                          float *x, float *y) {
  *x = 0.f;
  *y = 0.f;
  const float invert_x = (params.invert & 1) ? -1.f : 1.f;
  const float invert_y = (params.invert & 2) ? -1.f : 1.f;
  const float yx_ratio = params.yx_ratio_x100 / 100.f;
  const float exponent =
      params.exponent_x100
          ? Clamp(params.exponent_x100 / 100.f, 0.1f, 10.f)
          : 1.f;
  scale = Clamp(scale, 0.f, 1.f);

  if (params.mode == MouseMode::Position) {
    const float gain =
        1.f / float(params.position_range ? params.position_range : 1000);
    px_ = Finite(px_ + float(dx) * gain * invert_x);
    py_ = Finite(py_ + float(dy) * gain * yx_ratio * invert_y);
    float radius = Sqrt(px_ * px_ + py_ * py_);
    if (params.spring_per_s_x10 && radius > 0.f) {
      const float reduced =
          Clamp(radius - params.spring_per_s_x10 / 10.f * dt_ms / 1000.f,
                0.f, 1.f);
      px_ *= reduced / radius;
      py_ *= reduced / radius;
      radius = reduced;
    }
    if (radius > 1.f) {
      px_ /= radius;
      py_ /= radius;
      radius = 1.f;
    }
    if (!(radius > 0.f)) {
      px_ = 0.f;
      py_ = 0.f;
      return false;
    }
    CompensateDeadzone(params, px_ / radius, py_ / radius,
                       Pow(radius, exponent) * scale, x, y);
    return *x != 0.f || *y != 0.f;
  }
  if (params.mode != MouseMode::Velocity) return false;

  float velocity_x = 0.f;
  float velocity_y = 0.f;
  Velocity(now_us, params.smoothing_ms, &velocity_x, &velocity_y);
  velocity_x *= invert_x;
  velocity_y *= yx_ratio * invert_y;
  const float speed = Sqrt(velocity_x * velocity_x + velocity_y * velocity_y);
  const bool moving = speed > 0.f;
  float dir_x = moving ? velocity_x / speed : 0.f;
  float dir_y = moving ? velocity_y / speed : 0.f;
  float level =
      Pow(speed * (params.sensitivity_x100 / 100.f) * kSensBase, exponent);

  const float boost = Clamp(params.boost_x100 / 100.f, 1.f, 5.f);
  if (boost > 1.f) {
    const float ramp = Clamp((level - 0.5f) / 0.5f, 0.f, 1.f);
    level *= 1.f + (boost - 1.f) * ramp;
  }
  level *= scale;

  if (boost > 1.f && dt_ms > 0.f) {
    if (level > 1.f) {
      if (carry_ > 0.f && dir_x * carry_x_ + dir_y * carry_y_ < 0.f)
        carry_ = 0.f;
      carry_ = Clamp(carry_ + (level - 1.f) * dt_ms, 0.f, kCarryCapMs);
      carry_x_ = dir_x;
      carry_y_ = dir_y;
      level = 1.f;
    } else if (carry_ > 0.f) {
      const bool reversed =
          moving && dir_x * carry_x_ + dir_y * carry_y_ < 0.f;
      const bool stale = !moving && now_us - last_motion_us_ > 200000;
      if (reversed || stale) {
        carry_ = 0.f;
      } else {
        const float extra = Clamp(carry_ / dt_ms, 0.f, 1.f - level);
        level += extra;
        carry_ = Clamp(carry_ - extra * dt_ms, 0.f, kCarryCapMs);
        if (!moving) {
          dir_x = carry_x_;
          dir_y = carry_y_;
        }
      }
    }
  } else if (boost <= 1.f) {
    carry_ = 0.f;
  }

  level = Clamp(level, 0.f, 1.f);
  if (level <= 0.f) return false;
  CompensateDeadzone(params, dir_x, dir_y, level, x, y);
  return *x != 0.f || *y != 0.f;
}

}
