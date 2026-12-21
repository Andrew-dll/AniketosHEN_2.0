#pragma once

#include <stddef.h>
#include <stdint.h>

namespace aniketos::kbm {

using Input = uint16_t;
constexpr Input kInputNone = 0;
constexpr Input kKeyFirst = 0x0001, kKeyLast = 0x00ff;
constexpr Input kMouseButtonFirst = 0x0100;
constexpr Input kMouseLeft = 0x0100, kMouseRight = 0x0101, kMouseMiddle = 0x0102,
                kMouseBack = 0x0103, kMouseForward = 0x0104;
constexpr Input kMouseButtonLast = 0x0107;
constexpr Input kWheelUp = 0x0110, kWheelDown = 0x0111, kWheelLeft = 0x0112,
                kWheelRight = 0x0113;
constexpr Input kMouseMoveRight = 0x0120, kMouseMoveLeft = 0x0121,
                kMouseMoveDown = 0x0122, kMouseMoveUp = 0x0123;
constexpr int kInputCount = 0x0124;

enum PadButton : uint32_t {
  kPadL3 = 0x00000002,
  kPadR3 = 0x00000004,
  kPadOptions = 0x00000008,
  kPadUp = 0x00000010,
  kPadRight = 0x00000020,
  kPadDown = 0x00000040,
  kPadLeft = 0x00000080,
  kPadL2 = 0x00000100,
  kPadR2 = 0x00000200,
  kPadL1 = 0x00000400,
  kPadR1 = 0x00000800,
  kPadTriangle = 0x00001000,
  kPadCircle = 0x00002000,
  kPadCross = 0x00004000,
  kPadSquare = 0x00008000,
  kPadTouchpad = 0x00100000,
  kPadIntercepted = 0x80000000,
};

enum Axis : uint8_t { kAxisLX = 0, kAxisLY = 1, kAxisRX = 2, kAxisRY = 3 };
enum Trigger : uint8_t { kTriggerL2 = 0, kTriggerR2 = 1 };

struct PadState {
  uint32_t buttons;
  uint8_t lx, ly, rx, ry;
  uint8_t l2, r2;
  uint8_t active;
  uint8_t reserved;
};

enum class OutputKind : uint8_t {
  None = 0,
  Button,
  AxisDirection,
  Trigger,
  LayerHold,
  LayerToggle,
  Macro,
  StickScale,
  MappingToggle,
};

struct Ramp {
  uint16_t rise_ms;
  uint16_t fall_ms;
  uint16_t curve_x100;
  uint16_t reserved;
};

struct Output {
  OutputKind kind;
  uint8_t axis;
  uint8_t trigger;
  uint8_t layer;
  uint8_t macro;
  uint8_t reserved[3];
  uint32_t buttons;
  int16_t value;
  uint16_t reserved2;
  Ramp ramp;
};

enum class Gesture : uint8_t {
  Press = 0,
  Tap,
  LongPress,
  DoubleTap,
  Release,
};

enum class Mode : uint8_t {
  Hold = 0,
  Toggle,
  Turbo,
  Pulse,
};

constexpr int kMaxOutputsPerBinding = 4;
constexpr int kMaxModifiers = 2;

struct Binding {
  Input input;
  Input modifiers[kMaxModifiers];
  uint8_t layer;
  Gesture gesture;
  Mode mode;
  uint8_t output_count;
  uint8_t turbo_hz;
  uint8_t turbo_duty;
  uint16_t tap_ms;
  uint16_t long_ms;
  uint16_t double_ms;
  uint16_t pulse_ms;
  Output outputs[kMaxOutputsPerBinding];
};

enum class MouseMode : uint8_t {
  Off = 0,
  Velocity,
  Position,
};

enum class DeadzoneShape : uint8_t { Circular = 0, Square = 1 };

struct MouseParams {
  MouseMode mode;
  uint8_t stick;
  DeadzoneShape deadzone_shape;
  uint8_t invert;
  uint16_t sensitivity_x100;
  uint16_t yx_ratio_x100;
  uint16_t exponent_x100;
  uint16_t deadzone_x1000;
  uint16_t outer_x1000;
  uint16_t smoothing_ms;
  uint16_t boost_x100;
  uint16_t position_range;
  uint16_t spring_per_s_x10;
  uint16_t reserved;
};

enum class Opposing : uint8_t {
  LastWins = 0,
  Neutral,
  FirstWins,
};

constexpr int kMaxLayers = 8;

struct Layer {
  char name[24];
  MouseParams mouse;
  uint8_t mouse_inherit;
  Opposing opposing;
  uint16_t mouse_digital_threshold;
  uint8_t reserved[4];
};

struct MacroStep {
  uint32_t buttons;
  int16_t axes[4];
  uint8_t l2, r2;
  uint16_t duration_ms;
};

constexpr int kMaxMacros = 32;
constexpr int kMaxMacroSteps = 512;

struct Macro {
  uint16_t first_step;
  uint16_t step_count;
  uint8_t repeat_while_held;
  uint8_t reserved[3];
};

constexpr uint32_t kBlobMagic = 0x314d424bu;
constexpr uint16_t kBlobVersion = 1;
constexpr int kMaxBindings = 256;

struct ProfileBlob {
  uint32_t magic;
  uint16_t version;
  uint16_t size;
  uint8_t enabled;
  uint8_t layer_count;
  uint8_t macro_count;
  uint8_t reserved0;
  uint16_t binding_count;
  uint16_t macro_step_count;
  Input suspend_key;
  uint16_t trigger_button_threshold;
  uint8_t merge_real_pad;
  uint8_t reserved1[3];
  Layer layers[kMaxLayers];
  Binding bindings[kMaxBindings];
  Macro macros[kMaxMacros];
  MacroStep macro_steps[kMaxMacroSteps];
};

constexpr uint64_t kControlHint = 0x3f0000000ull;
constexpr uint64_t kControlMagic = 0x3243545243424b4dull;
constexpr uint32_t kControlLayoutVersion = 2;
constexpr int kMaxHookSlots = 16;
constexpr uint32_t kStatusRunning = 1u << 0, kStatusHooked = 1u << 1,
                   kStatusMouseOpen = 1u << 2, kStatusKeyboardOpen = 1u << 3;

struct ControlPage {
  uint64_t magic;
  uint32_t layout_version;
  uint32_t page_size;
  volatile uint32_t agent_generation;
  volatile uint32_t profile_generation;
  volatile uint32_t agent_status;
  volatile uint32_t heartbeat;
  uint32_t agent_build;
  uint32_t reserved0;
  uint64_t hook_slots[kMaxHookSlots];
  uint64_t hook_originals[kMaxHookSlots];
  uint32_t hook_kinds[kMaxHookSlots];
  uint32_t hook_count;
  uint32_t reserved1;
  volatile uint64_t lower_layer;
  uint32_t reserved[4];
  ProfileBlob profile;
};

static_assert(offsetof(ControlPage, lower_layer) == 368 &&
                  offsetof(ControlPage, profile) == 392,
              "ControlPage: lower_layer took reserved room, nothing moved");
static_assert(sizeof(ProfileBlob) < 65536, "ProfileBlob.size is 16-bit");

}
