/* Copyright (C) 2026 AniketosHEN */
#include "kbm_toolbox_internal.hpp"

#include <aniketos/kbm_names.hpp>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <iterator>

namespace kbm_toolbox {
namespace {

constexpr const char *kArrow = " → ";

std::string buttons_name(uint32_t mask) {
  std::string result;
  for (const PadName &pad : kPadNames)
    if (mask & pad.mask) {
      if (!result.empty())
        result += " + ";
      result += pad_name(pad);
    }
  return result;
}

std::string with_strength(std::string name, const kb::OutputDef &output) {
  const int strength = pct(output.value, 32767);
  return strength < 100 ? name + " " + fmt_pct(strength) : name;
}

}

std::string pad_name(const PadName &n) { return n.key ? tr(n.key) : n.literal; }

int direction_of(const kb::OutputDef &o) {
  for (size_t d = 0; d < std::size(kDirections); ++d)
    if (kDirections[d].axis == o.axis &&
        kDirections[d].positive == (o.value > 0))
      return static_cast<int>(d);
  return 0;
}

int pct(long v, long full) {
  return static_cast<int>((std::labs(v) * 100 + full / 2) / full);
}

std::string fmt_ms(long v) { return format("kbm.unit.ms", static_cast<int>(v)); }
std::string fmt_pct(long v) { return format("kbm.unit.pct", static_cast<int>(v)); }
std::string fmt_permille(long v) {
  return format("kbm.unit.pct", static_cast<int>(v / 10));
}
std::string fmt_x100(long v) {
  char text[16];
  std::snprintf(text, sizeof(text), "%ld.%02ld", v / 100, v % 100);
  return text;
}
std::string fmt_counts(long v) {
  return format("kbm.unit.counts", static_cast<int>(v));
}
std::string fmt_hz(long v) { return format("kbm.unit.hz", static_cast<int>(v)); }
std::string fmt_spring(long v) {
  if (v == 0)
    return tr("kbm.mouse.mode.off");
  char text[16];
  std::snprintf(text, sizeof(text), "%ld.%ld", v / 10, v % 10);
  return format("kbm.unit.per_s", text);
}

std::string layer_name(int i) {
  return i == 0 ? tr("kbm.layer.base") : s_edit.profile.layers[i].name;
}

std::string output_summary(const kb::OutputDef &output) {
  switch (output.kind) {
  case kb::OutputKind::None:
    return tr("kbm.sum.block");
  case kb::OutputKind::Button:
    return output.buttons ? buttons_name(output.buttons) : tr("kbm.sum.no_buttons");
  case kb::OutputKind::AxisDirection:
    return with_strength(tr(kDirections[direction_of(output)].key), output);
  case kb::OutputKind::Trigger:
    return with_strength(output.trigger == kb::kTriggerL2 ? "L2" : "R2", output);
  case kb::OutputKind::LayerHold:
    return format("kbm.sum.layer_hold", output.layer.c_str());
  case kb::OutputKind::LayerToggle:
    return format("kbm.sum.layer_toggle", output.layer.c_str());
  case kb::OutputKind::Macro:
    return format("kbm.sum.macro", output.macro.c_str());
  case kb::OutputKind::StickScale:
    return format("kbm.sum.scale",
                  tr(output.axis ? "kbm.stick.right" : "kbm.stick.left"),
                  pct(output.value, 32767));
  case kb::OutputKind::MappingToggle:
    return tr("kbm.kind.suspend");
  }
}

const char *kind_key(kb::OutputKind kind) {
  switch (kind) {
  case kb::OutputKind::None: return "kbm.kind.block";
  case kb::OutputKind::Button: return "kbm.kind.button";
  case kb::OutputKind::AxisDirection: return "kbm.kind.axis";
  case kb::OutputKind::Trigger: return "kbm.kind.trigger";
  case kb::OutputKind::LayerHold:
  case kb::OutputKind::LayerToggle: return "kbm.kind.layer";
  case kb::OutputKind::Macro: return "kbm.kind.macro";
  case kb::OutputKind::StickScale: return "kbm.kind.scale";
  case kb::OutputKind::MappingToggle: return "kbm.kind.suspend";
  }
}

std::string chord_name(const kb::BindingDef &binding) {
  std::string name;
  for (kb::Input modifier : binding.modifiers)
    if (modifier != kb::kInputNone)
      name += input_name(modifier) + " + ";
  return name + (binding.input == kb::kInputNone ? tr("kbm.input.none")
                                                 : input_name(binding.input));
}

std::string binding_title(const kb::BindingDef &binding) {
  std::string outputs;
  for (const kb::OutputDef &output : binding.outputs)
    outputs += (outputs.empty() ? "" : ", ") + output_summary(output);
  return chord_name(binding) + kArrow +
         (outputs.empty() ? tr("kbm.sum.nothing") : outputs);
}

std::string gesture_summary(const kb::BindingDef &binding) {
  std::string summary = pick(kGestureKeys, static_cast<long>(binding.gesture));
  switch (binding.gesture) {
  case kb::Gesture::Tap:
    return summary + " · " + fmt_ms(binding.tap_ms);
  case kb::Gesture::LongPress:
    return summary + " · " + fmt_ms(binding.long_ms);
  case kb::Gesture::DoubleTap:
    return summary + " · " + fmt_ms(binding.double_ms);
  default:
    return summary;
  }
}

std::string mode_summary(const kb::BindingDef &binding) {
  std::string summary = pick(kModeKeys, static_cast<long>(binding.mode));
  if (binding.mode == kb::Mode::Turbo)
    return summary + " · " + fmt_hz(binding.turbo_hz);
  if (binding.mode == kb::Mode::Pulse)
    return summary + " · " + fmt_ms(binding.pulse_ms);
  return summary;
}

std::string mouse_summary(const kb::LayerDef &layer_def) {
  if (&layer_def != &s_edit.profile.layers[0] && layer_def.mouse_inherit)
    return tr("kbm.mouse.inherit");
  if (layer_def.mouse.mode == kb::MouseMode::Off)
    return tr("kbm.mouse.mode.off");
  return std::string(tr(layer_def.mouse.stick ? "kbm.stick.right"
                                              : "kbm.stick.left")) +
         " · " +
         pick(kMouseModeKeys, static_cast<long>(layer_def.mouse.mode)) +
         " · " + fmt_x100(layer_def.mouse.sensitivity_x100);
}

std::string step_summary(const kb::MacroStep &macro_step) {
  std::string summary = buttons_name(macro_step.buttons);
  const auto append = [&](const std::string &part) {
    if (!summary.empty())
      summary += " + ";
    summary += part;
  };
  for (int stick = 0; stick < 2; ++stick) {
    const int first_axis = stick * 2;
    if (macro_step.axes[first_axis] != INT16_MIN ||
        macro_step.axes[first_axis + 1] != INT16_MIN)
      append(tr(stick == 0 ? "kbm.stick.left" : "kbm.stick.right"));
  }
  if (macro_step.l2)
    append("L2");
  if (macro_step.r2)
    append("R2");
  return summary.empty() ? tr("kbm.step.wait") : summary;
}

std::string input_name(kb::Input input) {
  static constexpr const char *kMouseButtons[] = {
      "kbm.in.mouse_left", "kbm.in.mouse_right", "kbm.in.mouse_middle",
      "kbm.in.mouse_back", "kbm.in.mouse_forward",
  };
  static constexpr const char *kWheelDirections[] = {
      "kbm.in.wheel_up", "kbm.in.wheel_down", "kbm.in.wheel_left",
      "kbm.in.wheel_right",
  };
  static constexpr const char *kMoveDirections[] = {
      "kbm.in.move_right", "kbm.in.move_left", "kbm.in.move_down",
      "kbm.in.move_up",
  };
  if (input == kb::kInputNone)
    return tr("kbm.input.none");
  if (input >= kb::kMouseLeft && input <= kb::kMouseForward)
    return tr(kMouseButtons[input - kb::kMouseLeft]);
  if (input > kb::kMouseForward && input <= kb::kMouseButtonLast)
    return format("kbm.in.mouse_n", input - kb::kMouseButtonFirst + 1);
  if (input >= kb::kWheelUp && input <= kb::kWheelRight)
    return tr(kWheelDirections[input - kb::kWheelUp]);
  if (input >= kb::kMouseMoveRight && input <= kb::kMouseMoveUp)
    return tr(kMoveDirections[input - kb::kMouseMoveRight]);
  const std::string name = kb::InputDisplayName(input);
  return name.empty() ? tr("kbm.input.none") : name;
}

}
