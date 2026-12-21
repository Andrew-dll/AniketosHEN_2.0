#pragma once

#include <aniketos/kbm_analog.hpp>
#include <aniketos/kbm_types.hpp>

#include <stdint.h>

namespace aniketos::kbm {

constexpr int kInputBytes = (kInputCount + 7) / 8;

struct InputFrame {
  uint64_t now_us;
  uint8_t down[kInputBytes];
  int16_t wheel_v, wheel_h;
  int32_t mouse_dx, mouse_dy;
};

class Engine {
public:
  Engine() { SetProfile(nullptr); }

  void SetProfile(const ProfileBlob *profile);
  void Reset();
  void Tick(const InputFrame &in, PadState *out);

private:
  struct InputState {
    uint64_t press_us, release_us;
    uint64_t held_us;
    uint32_t tap_defer_us;
    uint8_t is_double_tap;
  };

  struct BindingState {
    uint64_t pulse_end_us;
    uint64_t tap_deadline_us;
    uint64_t mode_end_us;
    uint64_t turbo_end_us;
    uint64_t on_since_us;
    uint8_t armed, double_tap, firing, latch, output, output_rise;
    uint8_t pulse_pending, mode_pending;
    uint8_t turbo_on;
  };

  struct MacroRun {
    uint64_t step_start_us;
    uint16_t owner_binding, step;
    uint8_t output_index, macro_index, active;
  };

  static constexpr int kMaxRunning = 8;
  static constexpr int kWheelInputs = 4;
  static constexpr int kWheelQueueCap = 3;

  void ReleaseAll();
  void OnPress(int input, uint8_t mask, uint64_t now);
  void EvaluateBinding(int binding_index, uint64_t now);
  void StartMacro(int binding_index, int output_index, uint64_t now);
  uint8_t TopLayer(uint8_t mask) const;
  int MouseLayer(uint8_t mask) const;

  static bool IsBitSet(const uint8_t *bits, int index) {
    return (bits[index >> 3] & (1u << (index & 7))) != 0;
  }

  bool IsDown(int input) const { return IsBitSet(down_, input); }
  bool IsPressed(int input) const { return IsBitSet(pressed_, input); }
  bool IsReleased(int input) const { return IsBitSet(released_, input); }

  const ProfileBlob *profile_ = nullptr;
  uint16_t binding_count_ = 0;
  uint8_t layer_count_ = 1;

  uint16_t input_first_[kInputCount];
  uint16_t input_count_[kInputCount];
  uint16_t binding_order_[kMaxBindings];
  uint8_t binding_valid_[kMaxBindings];
  uint8_t modifier_count_[kMaxBindings];
  uint8_t has_layer_output_[kMaxBindings];
  uint8_t has_mapping_toggle_[kMaxBindings];
  uint8_t input_has_layer_output_[kInputBytes];
  uint8_t input_has_mapping_toggle_[kInputBytes];
  uint16_t wheel_pulse_ms_[kWheelInputs];

  uint64_t now_us_ = 0;
  bool have_time_ = false;
  bool resync_ = true;
  bool suspended_ = false;
  uint8_t down_[kInputBytes];
  uint8_t previous_down_[kInputBytes];
  uint8_t pressed_[kInputBytes];
  uint8_t released_[kInputBytes];
  InputState input_states_[kInputCount];
  BindingState binding_states_[kMaxBindings];
  float output_levels_[kMaxBindings][kMaxOutputsPerBinding];
  MacroRun macro_runs_[kMaxRunning];
  uint8_t layer_toggled_ = 0, layer_hold_ = 0, layer_mask_ = 1;
  uint8_t suspended_layer_mask_ = 1;
  uint8_t wheel_queue_[kWheelInputs];
  uint8_t wheel_on_[kWheelInputs];
  uint64_t wheel_end_us_[kWheelInputs];
  uint8_t move_on_[4];
  int mouse_layer_ = -1;
  analog::MouseStick mouse_stick_;
  float dither_[2][2];
};

}
