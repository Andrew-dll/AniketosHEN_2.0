#pragma once

#include <aniketos/kbm_types.hpp>

#include <stddef.h>

#include <string>
#include <vector>

namespace aniketos::kbm {

constexpr int kProfileSchema = 1;
constexpr Input kDefaultSuspendKey = 0x48;

using Warnings = std::vector<std::string>;

inline void Warn(Warnings *warnings, const std::string &message) {
  if (warnings)
    warnings->push_back(message);
}

constexpr size_t kMaxProfileNameBytes = 48;
constexpr size_t kMaxLabelBytes = 48;
constexpr size_t kMaxLayerNameBytes = sizeof(Layer::name) - 1;
constexpr size_t kMaxMacroNameBytes = 32;

bool IsValidSuspendKey(Input key);

struct OutputDef {
  OutputKind kind = OutputKind::None;
  uint32_t buttons = 0;
  uint8_t axis = 0;
  uint8_t trigger = 0;
  int16_t value = 0;
  Ramp ramp{0, 0, 100, 0};
  std::string layer;
  std::string macro;
  std::string raw;
};

struct BindingDef {
  Input input = kInputNone;
  Input modifiers[kMaxModifiers] = {};
  Gesture gesture = Gesture::Press;
  Mode mode = Mode::Hold;
  uint8_t turbo_hz = 10;
  uint8_t turbo_duty = 50;
  uint16_t tap_ms = 200;
  uint16_t long_ms = 400;
  uint16_t double_ms = 250;
  uint16_t pulse_ms = 60;
  std::vector<OutputDef> outputs;
  std::string label;
  std::string raw;
};

struct LayerDef {
  LayerDef();

  std::string name;
  bool mouse_inherit = false;
  MouseParams mouse;
  Opposing opposing = Opposing::LastWins;
  uint16_t mouse_digital_threshold = 2000;
  std::vector<BindingDef> bindings;
};

struct MacroDef {
  std::string name;
  bool repeat_while_held = false;
  std::vector<MacroStep> steps;
};

struct Profile {
  std::string name;
  bool enabled = true;
  bool merge_real_pad = true;
  uint16_t trigger_button_threshold = 30;
  std::vector<LayerDef> layers;
  std::vector<MacroDef> macros;
};

Profile DefaultProfile();

void Validate(Profile &profile, Warnings *warnings = nullptr);

bool Compile(const Profile &profile, ProfileBlob *out,
             Input suspend_key = kDefaultSuspendKey,
             Warnings *warnings = nullptr);

}
