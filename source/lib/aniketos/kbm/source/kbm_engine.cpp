#include <aniketos/kbm_engine.hpp>

namespace aniketos::kbm {
namespace {

using analog::Clamp;

constexpr uint16_t kDefaultTapMs = 200;
constexpr uint16_t kDefaultLongMs = 400;
constexpr uint16_t kDefaultDoubleMs = 250;
constexpr uint16_t kDefaultPulseMs = 60;
constexpr uint16_t kDefaultSmoothingMs = 12;
constexpr uint16_t kDefaultMoveThreshold = 1500;
constexpr uint32_t kMaxFrameUs = 100000;
constexpr uint8_t kDefaultTurboHz = 10;
constexpr uint8_t kMaxTurboHz = 30;
constexpr uint8_t kDefaultTurboDuty = 50;
constexpr uint8_t kMinTurboDuty = 10;
constexpr uint8_t kMaxTurboDuty = 90;
constexpr int kMaxPendingPulses = 3;
constexpr uint64_t kNeverUs = ~uint64_t(0);

uint64_t Ms(uint16_t value, uint16_t default_ms) {
  return uint64_t(value ? value : default_ms) * 1000u;
}

void SetBit(uint8_t *bits, int index, bool on) {
  const uint8_t mask = uint8_t(1u << (index & 7));
  if (on)
    bits[index >> 3] |= mask;
  else
    bits[index >> 3] &= uint8_t(~mask);
}

float Unit(int16_t value) {
  return Clamp(float(value) / 32767.f, -1.f, 1.f);
}

uint8_t Byte(float value) {
  return uint8_t(Clamp(value, 0.f, 1.f) * 255.f + 0.5f);
}

bool QueuePulse(uint64_t *end_us, uint8_t *pending, bool trigger, uint64_t now,
                uint64_t pulse_us) {
  if (trigger && *pending < kMaxPendingPulses)
    ++*pending;
  if (*pending && (!*end_us || now >= *end_us + pulse_us)) {
    --*pending;
    *end_us = now + pulse_us;
    return true;
  }
  return false;
}

}

void Engine::SetProfile(const ProfileBlob *profile) {
  profile_ = nullptr;
  binding_count_ = 0;
  layer_count_ = 1;
  __builtin_memset(input_first_, 0, sizeof input_first_);
  __builtin_memset(input_count_, 0, sizeof input_count_);
  __builtin_memset(binding_valid_, 0, sizeof binding_valid_);
  __builtin_memset(input_has_layer_output_, 0, sizeof input_has_layer_output_);
  __builtin_memset(input_has_mapping_toggle_, 0,
                   sizeof input_has_mapping_toggle_);
  for (uint16_t &ms : wheel_pulse_ms_)
    ms = kDefaultPulseMs;

  if (profile && profile->magic == kBlobMagic &&
      profile->version == kBlobVersion &&
      profile->size == sizeof(ProfileBlob)) {
    profile_ = profile;
    binding_count_ = profile->binding_count < kMaxBindings
                         ? profile->binding_count
                         : kMaxBindings;
    layer_count_ = profile->layer_count < 1
                       ? 1
                       : profile->layer_count > kMaxLayers ? kMaxLayers
                                                           : profile->layer_count;
    uint16_t wheel_max[kWheelInputs] = {};
    for (int b = 0; b < binding_count_; ++b) {
      const Binding &binding = profile->bindings[b];
      bool valid = binding.input != kInputNone &&
                   binding.input < kInputCount &&
                   binding.layer < layer_count_ &&
                   binding.output_count <= kMaxOutputsPerBinding;
      int modifiers = 0;
      for (Input modifier : binding.modifiers) {
        if (modifier == kInputNone)
          continue;
        valid = valid && modifier < kInputCount && modifier != binding.input;
        ++modifiers;
      }
      binding_valid_[b] = valid;
      modifier_count_[b] = uint8_t(modifiers);
      has_layer_output_[b] = 0;
      has_mapping_toggle_[b] = 0;
      if (!valid)
        continue;
      ++input_count_[binding.input];
      for (int k = 0; k < binding.output_count; ++k) {
        const OutputKind kind = binding.outputs[k].kind;
        if (kind == OutputKind::LayerHold ||
            kind == OutputKind::LayerToggle) {
          has_layer_output_[b] = 1;
          SetBit(input_has_layer_output_, binding.input, true);
        } else if (kind == OutputKind::MappingToggle) {
          has_mapping_toggle_[b] = 1;
          SetBit(input_has_mapping_toggle_, binding.input, true);
        }
      }
      const int wheel = int(binding.input) - kWheelUp;
      if (wheel >= 0 && wheel < kWheelInputs &&
          binding.pulse_ms > wheel_max[wheel])
        wheel_max[wheel] = binding.pulse_ms;
    }
    for (int w = 0; w < kWheelInputs; ++w)
      if (wheel_max[w])
        wheel_pulse_ms_[w] = wheel_max[w];

    uint16_t next[kInputCount];
    uint16_t offset = 0;
    for (int i = 0; i < kInputCount; ++i) {
      input_first_[i] = next[i] = offset;
      offset = uint16_t(offset + input_count_[i]);
    }
    for (int b = 0; b < binding_count_; ++b)
      if (binding_valid_[b])
        binding_order_[next[profile->bindings[b].input]++] = uint16_t(b);
  }
  ReleaseAll();
}

void Engine::Reset() {
  suspended_ = false;
  suspended_layer_mask_ = 1;
  ReleaseAll();
}

void Engine::ReleaseAll() {
  __builtin_memset(input_states_, 0, sizeof input_states_);
  __builtin_memset(binding_states_, 0, sizeof binding_states_);
  __builtin_memset(output_levels_, 0, sizeof output_levels_);
  __builtin_memset(macro_runs_, 0, sizeof macro_runs_);
  __builtin_memset(wheel_queue_, 0, sizeof wheel_queue_);
  __builtin_memset(wheel_on_, 0, sizeof wheel_on_);
  __builtin_memset(wheel_end_us_, 0, sizeof wheel_end_us_);
  __builtin_memset(move_on_, 0, sizeof move_on_);
  __builtin_memset(dither_, 0, sizeof dither_);
  layer_toggled_ = layer_hold_ = 0;
  layer_mask_ = 1;
  mouse_layer_ = -1;
  mouse_stick_.Reset();
  resync_ = true;
}

uint8_t Engine::TopLayer(uint8_t mask) const {
  for (int layer = kMaxLayers - 1; layer > 0; --layer)
    if (mask & (1u << layer))
      return uint8_t(layer);
  return 0;
}

int Engine::MouseLayer(uint8_t mask) const {
  for (int layer = kMaxLayers - 1; layer > 0; --layer)
    if ((mask & (1u << layer)) && !profile_->layers[layer].mouse_inherit)
      return layer;
  return 0;
}

void Engine::OnPress(int input, uint8_t mask, uint64_t now) {
  InputState &state = input_states_[input];
  const uint64_t previous_release_us = state.release_us;
  const uint64_t previous_held_us = state.held_us;
  const bool previous_double = state.is_double_tap;
  state.press_us = now;
  state.is_double_tap = 0;
  uint32_t defer_us = 0;
  const int first = input_first_[input];
  const int count = input_count_[input];
  for (int j = 0; j < count; ++j) {
    BindingState &binding = binding_states_[binding_order_[first + j]];
    binding.armed = 0;
    binding.double_tap = 0;
  }

  auto modifiers_held = [&](int b) {
    for (Input modifier : profile_->bindings[b].modifiers)
      if (modifier != kInputNone && !IsDown(modifier))
        return false;
    return true;
  };

  for (int layer = int(layer_count_) - 1; layer >= 0; --layer) {
    if (!(mask & (1u << layer)))
      continue;
    int best = -1;
    for (int j = 0; j < count; ++j) {
      const int b = binding_order_[first + j];
      if (profile_->bindings[b].layer == layer &&
          modifier_count_[b] > best && modifiers_held(b))
        best = modifier_count_[b];
    }
    if (best < 0)
      continue;
    for (int j = 0; j < count; ++j) {
      const int b = binding_order_[first + j];
      const Binding &binding = profile_->bindings[b];
      if (binding.layer != layer || modifier_count_[b] != best ||
          !modifiers_held(b))
        continue;
      BindingState &binding_state = binding_states_[b];
      binding_state.armed = 1;
      if (binding.gesture != Gesture::DoubleTap)
        continue;
      const uint64_t window_ms = Ms(binding.double_ms, kDefaultDoubleMs);
      if (window_ms > defer_us)
        defer_us = uint32_t(window_ms);
      binding_state.double_tap =
          previous_release_us && !previous_double &&
          now - previous_release_us <= window_ms &&
          previous_held_us < Ms(binding.tap_ms, kDefaultTapMs);
      if (binding_state.double_tap)
        state.is_double_tap = 1;
    }
    break;
  }
  state.tap_defer_us = defer_us;
}

void Engine::EvaluateBinding(int binding_index, uint64_t now) {
  const Binding &binding = profile_->bindings[binding_index];
  BindingState &state = binding_states_[binding_index];
  const InputState &input_state = input_states_[binding.input];
  const bool down = IsDown(binding.input);
  const bool released = IsReleased(binding.input);
  const uint64_t pulse_us = Ms(binding.pulse_ms, kDefaultPulseMs);
  bool level = false;
  bool event = false;

  switch (binding.gesture) {
  case Gesture::Press:
    level = state.armed && down;
    break;
  case Gesture::LongPress:
    level = state.armed && down &&
            now - input_state.press_us >= Ms(binding.long_ms, kDefaultLongMs);
    break;
  case Gesture::DoubleTap:
    level = state.armed && down && state.double_tap;
    break;
  case Gesture::Tap: {
    bool fire = false;
    if (state.tap_deadline_us && IsPressed(binding.input)) {
      fire = !input_state.is_double_tap;
      state.tap_deadline_us = 0;
    }
    if (state.armed && released && !input_state.is_double_tap &&
        input_state.held_us < Ms(binding.tap_ms, kDefaultTapMs)) {
      if (input_state.tap_defer_us)
        state.tap_deadline_us = now + input_state.tap_defer_us;
      else
        fire = true;
    }
    if (state.tap_deadline_us && now >= state.tap_deadline_us) {
      state.tap_deadline_us = 0;
      fire = true;
    }
    event = QueuePulse(&state.pulse_end_us, &state.pulse_pending, fire, now,
                       pulse_us);
    level = now < state.pulse_end_us;
    break;
  }
  case Gesture::Release:
    event = QueuePulse(&state.pulse_end_us, &state.pulse_pending,
                       state.armed && released, now, pulse_us);
    level = now < state.pulse_end_us;
    break;
  }

  const bool rise = event || (level && !state.firing);
  state.firing = level;
  bool output = level;
  switch (binding.mode) {
  case Mode::Hold:
    break;
  case Mode::Toggle:
    if (rise)
      state.latch ^= 1;
    output = state.latch;
    break;
  case Mode::Turbo: {
    const uint64_t hz =
        binding.turbo_hz
            ? (binding.turbo_hz > kMaxTurboHz ? kMaxTurboHz : binding.turbo_hz)
            : kDefaultTurboHz;
    const uint64_t duty =
        !binding.turbo_duty
            ? kDefaultTurboDuty
            : binding.turbo_duty < kMinTurboDuty
                  ? kMinTurboDuty
                  : binding.turbo_duty > kMaxTurboDuty ? kMaxTurboDuty
                                                       : binding.turbo_duty;
    const uint64_t on_us = 1000000u / hz * duty / 100;
    const uint64_t off_us = 1000000u / hz - on_us;
    if (!level) {
      state.turbo_on = 0;
    } else if (rise) {
      state.turbo_on = 1;
      state.turbo_end_us = now + on_us;
    } else if (now >= state.turbo_end_us) {
      state.turbo_on ^= 1;
      state.turbo_end_us = now + (state.turbo_on ? on_us : off_us);
    }
    output = state.turbo_on;
    break;
  }
  case Mode::Pulse:
    QueuePulse(&state.mode_end_us, &state.mode_pending, rise, now, pulse_us);
    output = now < state.mode_end_us;
    break;
  }
  state.output_rise = output && !state.output;
  if (state.output_rise)
    state.on_since_us = now;
  state.output = output;
}

void Engine::StartMacro(int binding_index, int output_index, uint64_t now) {
  const ProfileBlob &profile = *profile_;
  const uint8_t macro_id =
      profile.bindings[binding_index].outputs[output_index].macro;
  const int macro_count =
      profile.macro_count < kMaxMacros ? profile.macro_count : kMaxMacros;
  const int step_count = profile.macro_step_count < kMaxMacroSteps
                             ? profile.macro_step_count
                             : kMaxMacroSteps;
  if (macro_id >= macro_count)
    return;
  const Macro &macro = profile.macros[macro_id];
  if (!macro.step_count ||
      int(macro.first_step) + int(macro.step_count) > step_count)
    return;
  int slot = -1;
  for (int r = 0; r < kMaxRunning; ++r) {
    if (macro_runs_[r].active &&
        macro_runs_[r].owner_binding == binding_index &&
        macro_runs_[r].output_index == output_index)
      return;
    if (!macro_runs_[r].active && slot < 0)
      slot = r;
  }
  if (slot < 0)
    return;
  macro_runs_[slot] = {now, uint16_t(binding_index), 0, uint8_t(output_index),
                       macro_id, 1};
}

void Engine::Tick(const InputFrame &in, PadState *out) {
  PadState state = {};
  state.lx = state.ly = state.rx = state.ry = 128;

  const uint64_t now = in.now_us > now_us_ ? in.now_us : now_us_;
  const uint64_t elapsed = have_time_ ? now - now_us_ : 0;
  const bool gap = elapsed > kMaxFrameUs;
  const uint32_t dt_us = gap ? kMaxFrameUs : uint32_t(elapsed);
  const float dt_ms = float(dt_us) / 1000.f;
  const int32_t mouse_dx = gap ? 0 : in.mouse_dx;
  const int32_t mouse_dy = gap ? 0 : in.mouse_dy;
  now_us_ = now;
  have_time_ = true;

  if (!profile_ || !profile_->enabled) {
    if (!resync_)
      ReleaseAll();
    *out = state;
    return;
  }
  const ProfileBlob &profile = *profile_;

  __builtin_memcpy(down_, in.down, kInputBytes);
  SetBit(down_, kInputNone, false);
  for (int i = 0; i < kWheelInputs; ++i) {
    SetBit(down_, kWheelUp + i, false);
    SetBit(down_, kMouseMoveRight + i, false);
  }
  mouse_stick_.Push(now, dt_us, mouse_dx, mouse_dy);

  const int notches[kWheelInputs] = {
      in.wheel_v > 0 ? in.wheel_v : 0,
      in.wheel_v < 0 ? -in.wheel_v : 0,
      in.wheel_h < 0 ? -in.wheel_h : 0,
      in.wheel_h > 0 ? in.wheel_h : 0};
  for (int w = 0; w < kWheelInputs; ++w) {
    const int queued = wheel_queue_[w] + notches[w];
    wheel_queue_[w] =
        uint8_t(queued > kWheelQueueCap ? kWheelQueueCap : queued);
    if (now >= wheel_end_us_[w]) {
      if (wheel_on_[w]) {
        wheel_on_[w] = 0;
        wheel_end_us_[w] = now + wheel_pulse_ms_[w] * 1000ull;
      } else if (wheel_queue_[w]) {
        --wheel_queue_[w];
        wheel_on_[w] = 1;
        wheel_end_us_[w] = now + wheel_pulse_ms_[w] * 1000ull;
      }
    }
    SetBit(down_, kWheelUp + w, wheel_on_[w] != 0);
  }

  {
    const Layer &mouse_layer = profile.layers[MouseLayer(layer_mask_)];
    float velocity_x, velocity_y;
    mouse_stick_.Velocity(now,
                          mouse_layer.mouse.smoothing_ms
                              ? mouse_layer.mouse.smoothing_ms
                              : kDefaultSmoothingMs,
                          &velocity_x, &velocity_y);
    uint16_t threshold = kDefaultMoveThreshold;
    for (int layer = TopLayer(layer_mask_); layer >= 0; --layer)
      if ((layer_mask_ & (1u << layer)) &&
          profile.layers[layer].mouse_digital_threshold) {
        threshold = profile.layers[layer].mouse_digital_threshold;
        break;
      }
    const float on_at = threshold / 1000.f;
    const float off_at = on_at * 0.7f;
    const float speed[4] = {velocity_x, -velocity_x, velocity_y, -velocity_y};
    for (int d = 0; d < 4; ++d) {
      move_on_[d] = speed[d] >= (move_on_[d] ? off_at : on_at);
      SetBit(down_, kMouseMoveRight + d, move_on_[d] != 0);
    }
  }

  if (resync_) {
    __builtin_memcpy(previous_down_, down_, kInputBytes);
    resync_ = false;
  }
  for (int i = 0; i < kInputBytes; ++i) {
    pressed_[i] = uint8_t(down_[i] & ~previous_down_[i]);
    released_[i] = uint8_t(previous_down_[i] & ~down_[i]);
  }

  for (int i = 1; i < kInputCount; ++i)
    if (IsReleased(i)) {
      input_states_[i].held_us = now - input_states_[i].press_us;
      input_states_[i].release_us = now;
    }

  const int suspend_key = profile.suspend_key;
  if (suspend_key != kInputNone && suspend_key < kInputCount &&
      IsPressed(suspend_key)) {
    if (!suspended_)
      suspended_layer_mask_ = layer_mask_;
    suspended_ = !suspended_;
    ReleaseAll();
    __builtin_memcpy(previous_down_, down_, kInputBytes);
    resync_ = false;
    *out = state;
    return;
  }
  if (suspended_) {
    bool resume = false;
    for (int i = 1; i < kInputCount; ++i)
      if (IsPressed(i) && IsBitSet(input_has_mapping_toggle_, i))
        OnPress(i, suspended_layer_mask_, now);
    for (int b = 0; b < binding_count_; ++b)
      if (binding_valid_[b] && has_mapping_toggle_[b]) {
        EvaluateBinding(b, now);
        resume = resume || binding_states_[b].output_rise;
      }
    if (resume) {
      suspended_ = false;
      ReleaseAll();
    }
    __builtin_memcpy(previous_down_, down_, kInputBytes);
    resync_ = false;
    *out = state;
    return;
  }

  const uint8_t layer_bits = uint8_t((1u << layer_count_) - 1u);
  uint8_t mask = uint8_t((1u | layer_toggled_ | layer_hold_) & layer_bits);
  for (int pass = 0; pass < 2; ++pass) {
    const bool layer_pass = pass == 0;
    for (int i = 1; i < kInputCount; ++i)
      if (IsPressed(i) && IsBitSet(input_has_layer_output_, i) == layer_pass)
        OnPress(i, mask, now);
    for (int b = 0; b < binding_count_; ++b)
      if (binding_valid_[b] && bool(has_layer_output_[b]) == layer_pass)
        EvaluateBinding(b, now);
    if (!layer_pass)
      break;
    layer_hold_ = 0;
    for (int b = 0; b < binding_count_; ++b) {
      if (!binding_valid_[b] || !has_layer_output_[b])
        continue;
      const Binding &binding = profile.bindings[b];
      for (int k = 0; k < binding.output_count; ++k) {
        const Output &binding_output = binding.outputs[k];
        if (binding_output.layer == 0 ||
            binding_output.layer >= layer_count_)
          continue;
        const uint8_t bit = uint8_t(1u << binding_output.layer);
        if (binding_output.kind == OutputKind::LayerHold &&
            binding_states_[b].output)
          layer_hold_ |= bit;
        else if (binding_output.kind == OutputKind::LayerToggle &&
                 binding_states_[b].output_rise)
          layer_toggled_ ^= bit;
      }
    }
    mask = uint8_t((1u | layer_toggled_ | layer_hold_) & layer_bits);
  }
  layer_mask_ = mask;
  const int mouse_layer_index = MouseLayer(mask);
  if (mouse_layer_index != mouse_layer_) {
    mouse_stick_.Reset();
    mouse_stick_.Push(now, dt_us, mouse_dx, mouse_dy);
    mouse_layer_ = mouse_layer_index;
  }

  bool side_on[4][2] = {};
  uint64_t side_last[4][2] = {};
  uint64_t side_first[4][2] = {{kNeverUs, kNeverUs},
                               {kNeverUs, kNeverUs},
                               {kNeverUs, kNeverUs},
                               {kNeverUs, kNeverUs}};
  for (int b = 0; b < binding_count_; ++b) {
    if (!binding_valid_[b] || !binding_states_[b].output)
      continue;
    const Binding &binding = profile.bindings[b];
    for (int k = 0; k < binding.output_count; ++k) {
      const Output &binding_output = binding.outputs[k];
      if (binding_output.kind != OutputKind::AxisDirection ||
          binding_output.axis >= 4 || !binding_output.value)
        continue;
      const int side = binding_output.value > 0;
      const uint64_t since = binding_states_[b].on_since_us;
      side_on[binding_output.axis][side] = true;
      if (since > side_last[binding_output.axis][side])
        side_last[binding_output.axis][side] = since;
      if (since < side_first[binding_output.axis][side])
        side_first[binding_output.axis][side] = since;
    }
  }
  const Opposing opposing = profile.layers[TopLayer(mask)].opposing;
  bool suppress[4][2] = {};
  for (int axis = 0; axis < 4; ++axis) {
    if (!side_on[axis][0] || !side_on[axis][1])
      continue;
    int loser = -1;
    if (opposing == Opposing::FirstWins &&
        side_first[axis][0] != side_first[axis][1])
      loser = side_first[axis][0] < side_first[axis][1] ? 1 : 0;
    else if (opposing == Opposing::LastWins &&
             side_last[axis][0] != side_last[axis][1])
      loser = side_last[axis][0] > side_last[axis][1] ? 1 : 0;
    suppress[axis][0] = loser != 1;
    suppress[axis][1] = loser != 0;
  }

  uint32_t buttons = 0;
  float axis[4] = {};
  float trigger[2] = {};
  float scale[2] = {1.f, 1.f};
  bool want_suspend = false;
  for (int b = 0; b < binding_count_; ++b) {
    if (!binding_valid_[b])
      continue;
    const Binding &binding = profile.bindings[b];
    const BindingState &binding_state = binding_states_[b];
    for (int k = 0; k < binding.output_count; ++k) {
      const Output &binding_output = binding.outputs[k];
      switch (binding_output.kind) {
      case OutputKind::Button:
        if (binding_state.output)
          buttons |= binding_output.buttons;
        break;
      case OutputKind::AxisDirection: {
        if (binding_output.axis >= 4)
          break;
        const bool on = binding_state.output && binding_output.value &&
                        !suppress[binding_output.axis]
                                [binding_output.value > 0];
        output_levels_[b][k] = analog::RampStep(
            output_levels_[b][k], on, binding_output.ramp, dt_ms);
        axis[binding_output.axis] +=
            Unit(binding_output.value) *
            analog::RampShape(output_levels_[b][k], binding_output.ramp);
        break;
      }
      case OutputKind::Trigger: {
        if (binding_output.trigger > kTriggerR2)
          break;
        output_levels_[b][k] =
            analog::RampStep(output_levels_[b][k], binding_state.output,
                             binding_output.ramp, dt_ms);
        const float value =
            Clamp(Unit(binding_output.value), 0.f, 1.f) *
            analog::RampShape(output_levels_[b][k], binding_output.ramp);
        if (value > trigger[binding_output.trigger])
          trigger[binding_output.trigger] = value;
        break;
      }
      case OutputKind::StickScale:
        if (binding_state.output && binding_output.axis < 2) {
          const float value = Unit(binding_output.value);
          const float magnitude = value < 0.f ? -value : value;
          if (magnitude < scale[binding_output.axis])
            scale[binding_output.axis] = magnitude;
        }
        break;
      case OutputKind::Macro:
        if (binding_state.output_rise)
          StartMacro(b, k, now);
        break;
      case OutputKind::MappingToggle:
        if (binding_state.output_rise)
          want_suspend = true;
        break;
      default:
        break;
      }
    }
  }
  if (want_suspend) {
    suspended_layer_mask_ = layer_mask_;
    suspended_ = true;
    ReleaseAll();
    __builtin_memcpy(previous_down_, down_, kInputBytes);
    resync_ = false;
    *out = state;
    return;
  }

  float macro_axis[4] = {};
  bool macro_set[4] = {};
  float macro_trigger[2] = {};
  for (MacroRun &run : macro_runs_) {
    if (!run.active)
      continue;
    const Macro &macro = profile.macros[run.macro_index];
    const uint64_t duration_us =
        uint64_t(profile.macro_steps[macro.first_step + run.step]
                     .duration_ms) *
        1000u;
    if (now - run.step_start_us >= duration_us) {
      run.step_start_us = now;
      if (++run.step >= macro.step_count) {
        if (macro.repeat_while_held &&
            binding_states_[run.owner_binding].output)
          run.step = 0;
        else
          run.active = 0;
      }
    }
    if (!run.active)
      continue;
    const MacroStep &step =
        profile.macro_steps[macro.first_step + run.step];
    buttons |= step.buttons;
    for (int a = 0; a < 4; ++a)
      if (step.axes[a] != INT16_MIN) {
        macro_axis[a] = Unit(step.axes[a]);
        macro_set[a] = true;
      }
    const float l2 = step.l2 / 255.f;
    const float r2 = step.r2 / 255.f;
    if (l2 > macro_trigger[0])
      macro_trigger[0] = l2;
    if (r2 > macro_trigger[1])
      macro_trigger[1] = r2;
  }

  const MouseParams &mouse_params = profile.layers[mouse_layer_].mouse;
  uint8_t *stick_bytes[2][2] = {{&state.lx, &state.ly},
                                {&state.rx, &state.ry}};
  for (int stick = 0; stick < 2; ++stick) {
    float key_x = axis[2 * stick];
    float key_y = axis[2 * stick + 1];
    analog::ClampCircle(&key_x, &key_y);
    float x = macro_set[2 * stick] ? macro_axis[2 * stick]
                                   : key_x * scale[stick];
    float y = macro_set[2 * stick + 1] ? macro_axis[2 * stick + 1]
                                       : key_y * scale[stick];
    bool has_mouse = false;
    if (mouse_params.stick == stick &&
        mouse_params.mode != MouseMode::Off) {
      float mouse_x, mouse_y;
      has_mouse = mouse_stick_.Evaluate(mouse_params, now, dt_ms, mouse_dx,
                                        mouse_dy, scale[stick], &mouse_x,
                                        &mouse_y);
      if (has_mouse) {
        x += mouse_x;
        y += mouse_y;
      }
    }
    analog::ClampCircle(&x, &y);
    if (!has_mouse)
      dither_[stick][0] = dither_[stick][1] = 0.f;
    *stick_bytes[stick][0] =
        analog::Quantise(x, has_mouse ? &dither_[stick][0] : nullptr);
    *stick_bytes[stick][1] =
        analog::Quantise(y, has_mouse ? &dither_[stick][1] : nullptr);
  }

  const uint32_t trigger_bit[2] = {kPadL2, kPadR2};
  const int trigger_threshold =
      profile.trigger_button_threshold ? profile.trigger_button_threshold : 1;
  uint8_t *trigger_bytes[2] = {&state.l2, &state.r2};
  for (int t = 0; t < 2; ++t) {
    float value =
        trigger[t] > macro_trigger[t] ? trigger[t] : macro_trigger[t];
    if (buttons & trigger_bit[t])
      value = 1.f;
    *trigger_bytes[t] = Byte(value);
    if (*trigger_bytes[t] && *trigger_bytes[t] >= trigger_threshold)
      buttons |= trigger_bit[t];
  }

  state.buttons = buttons & ~uint32_t(kPadIntercepted);
  state.active = (state.buttons || state.lx != 128 || state.ly != 128 ||
                  state.rx != 128 || state.ry != 128 || state.l2 || state.r2)
                     ? 1
                     : 0;
  __builtin_memcpy(previous_down_, down_, kInputBytes);
  *out = state;
}

}
