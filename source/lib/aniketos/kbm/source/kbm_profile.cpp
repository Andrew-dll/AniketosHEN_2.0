#include <aniketos/kbm_names.hpp>
#include <aniketos/kbm_profile.hpp>

#include <stdint.h>
#include <string.h>

#include <initializer_list>
#include <string>
#include <vector>

namespace aniketos::kbm {
namespace {

static_assert(sizeof(ProfileBlob) <= 0xffff, "ProfileBlob::size is 16-bit");

constexpr uint32_t kAllButtons =
    kPadL3 | kPadR3 | kPadOptions | kPadUp | kPadRight | kPadDown | kPadLeft |
    kPadL2 | kPadR2 | kPadL1 | kPadR1 | kPadTriangle | kPadCircle | kPadCross |
    kPadSquare | kPadTouchpad;

template <typename T>
void clamp_field(T &value, long lo, long hi, const std::string &where,
                 const char *field, Warnings *warnings) {
  const long current = static_cast<long>(value);
  if (current >= lo && current <= hi) return;
  value = static_cast<T>(current < lo ? lo : hi);
  Warn(warnings, where + ": " + field + " out of range, set to " +
                     std::to_string(static_cast<long>(value)));
}

bool is_valid_input(Input input) {
  return input != kInputNone && input < kInputCount;
}

std::string truncate_utf8(const std::string &text, size_t max_bytes) {
  if (text.size() <= max_bytes) return text;
  size_t length = max_bytes;
  while (length > 0 &&
         (static_cast<unsigned char>(text[length]) & 0xc0) == 0x80) {
    --length;
  }
  return text.substr(0, length);
}

void truncate_field(std::string &text, size_t max_bytes,
                    const std::string &what, Warnings *warnings) {
  const std::string truncated = truncate_utf8(text, max_bytes);
  if (truncated == text) return;
  Warn(warnings, what + " too long, cut to '" + truncated + "'");
  text = truncated;
}

template <typename V>
int find_named_index(const V &items, const std::string &name) {
  for (size_t i = 0; i < items.size(); ++i)
    if (items[i].name == name) return static_cast<int>(i);
  return -1;
}

template <typename V>
void make_names_unique(V &items, const char *kind, size_t max_bytes,
                       Warnings *warnings) {
  const std::string prefix(kind);
  for (auto &item : items)
    truncate_field(item.name, max_bytes, prefix + " name", warnings);
  for (size_t i = 0; i < items.size(); ++i) {
    std::string &name = items[i].name;
    bool taken = name.empty();
    for (size_t j = 0; j < i && !taken; ++j)
      taken = items[j].name == name;
    if (!taken) continue;
    const std::string old = name;
    for (size_t suffix = i + 1;; ++suffix) {
      const std::string candidate = prefix + std::to_string(suffix);
      if (find_named_index(items, candidate) < 0) {
        name = candidate;
        break;
      }
    }
    if (!old.empty())
      Warn(warnings, prefix + " '" + old + "' repeated, renamed '" + name +
                         "'");
  }
}

void validate_mouse(MouseParams &mouse, const std::string &where,
                    Warnings *warnings) {
  clamp_field(mouse.mode, 0, static_cast<long>(MouseMode::Position), where,
              "mouse mode", warnings);
  clamp_field(mouse.stick, 0, 1, where, "mouse stick", warnings);
  clamp_field(mouse.deadzone_shape, 0,
              static_cast<long>(DeadzoneShape::Square), where,
              "deadzone shape", warnings);
  clamp_field(mouse.invert, 0, 3, where, "invert", warnings);
  clamp_field(mouse.sensitivity_x100, 1, 5000, where, "sensitivity", warnings);
  clamp_field(mouse.yx_ratio_x100, 0, 500, where, "Y/X ratio", warnings);
  clamp_field(mouse.exponent_x100, 25, 400, where, "exponent", warnings);
  clamp_field(mouse.deadzone_x1000, 0, 500, where, "deadzone", warnings);
  clamp_field(mouse.outer_x1000, 500, 1000, where, "outer deadzone", warnings);
  clamp_field(mouse.smoothing_ms, 4, 100, where, "smoothing", warnings);
  clamp_field(mouse.boost_x100, 100, 400, where, "boost", warnings);
  clamp_field(mouse.position_range, 50, 20000, where, "position range",
              warnings);
  clamp_field(mouse.spring_per_s_x10, 0, 1000, where, "spring", warnings);
  mouse.reserved = 0;
}

void validate_output(OutputDef &output, const std::string &where,
                     Warnings *warnings) {
  if (!output.raw.empty()) return;
  if (output.kind == OutputKind::AxisDirection)
    clamp_field(output.value, -32767, 32767, where, "value", warnings);
  else if (output.kind == OutputKind::Trigger ||
           output.kind == OutputKind::StickScale)
    clamp_field(output.value, 0, 32767, where, "value", warnings);
  clamp_field(output.ramp.rise_ms, 0, 10000, where, "rise", warnings);
  clamp_field(output.ramp.fall_ms, 0, 10000, where, "fall", warnings);
  clamp_field(output.ramp.curve_x100, 10, 1000, where, "curve", warnings);
  output.ramp.reserved = 0;
  output.layer = truncate_utf8(output.layer, kMaxLayerNameBytes);
  output.macro = truncate_utf8(output.macro, kMaxMacroNameBytes);
}

bool validate_modifiers(BindingDef &binding, std::string *reason) {
  Input modifiers[kMaxModifiers] = {};
  int count = 0;
  for (Input modifier : binding.modifiers) {
    if (modifier == kInputNone) continue;
    if (!is_valid_input(modifier)) {
      *reason = "modifier out of range";
      return false;
    }
    if (modifier == binding.input) {
      *reason = "modifier is the input itself";
      return false;
    }
    bool duplicate = false;
    for (int i = 0; i < count; ++i)
      duplicate = duplicate || modifiers[i] == modifier;
    if (!duplicate) modifiers[count++] = modifier;
  }
  memcpy(binding.modifiers, modifiers, sizeof(modifiers));
  return true;
}

bool same_trigger(const BindingDef &a, const BindingDef &b) {
  static_assert(kMaxModifiers == 2, "compare as an unordered pair");
  return a.input == b.input && a.gesture == b.gesture &&
         ((a.modifiers[0] == b.modifiers[0] &&
           a.modifiers[1] == b.modifiers[1]) ||
          (a.modifiers[0] == b.modifiers[1] &&
           a.modifiers[1] == b.modifiers[0]));
}

std::string binding_location(const LayerDef &layer, const BindingDef &binding) {
  const std::string input = InputName(binding.input);
  return "layer '" + layer.name + "' " +
         (input.empty() ? std::string("binding") : input);
}

bool pack_output(const OutputDef &output, int layer_count,
                 const Profile &profile, const std::vector<int> &macro_index,
                 Output *dst, const char **reason) {
  memset(dst, 0, sizeof(*dst));
  dst->kind = output.kind;
  dst->value = output.value;
  dst->ramp = output.ramp;
  if (!output.raw.empty()) {
    *reason = "unknown to this HEN";
    return false;
  }
  switch (output.kind) {
  case OutputKind::None:
  case OutputKind::MappingToggle:
    return true;
  case OutputKind::Button:
    dst->buttons = output.buttons & kAllButtons;
    if (dst->buttons) return true;
    *reason = "no button";
    return false;
  case OutputKind::AxisDirection:
    dst->axis = output.axis;
    if (output.axis <= kAxisRY) return true;
    *reason = "bad axis";
    return false;
  case OutputKind::Trigger:
    dst->trigger = output.trigger;
    if (output.trigger <= kTriggerR2) return true;
    *reason = "bad trigger";
    return false;
  case OutputKind::StickScale:
    dst->axis = output.axis;
    if (output.axis <= 1) return true;
    *reason = "bad stick";
    return false;
  case OutputKind::LayerHold:
  case OutputKind::LayerToggle: {
    const int index = find_named_index(profile.layers, output.layer);
    if (index < 0 || index >= layer_count) {
      *reason = "no such layer";
      return false;
    }
    dst->layer = static_cast<uint8_t>(index);
    return true;
  }
  case OutputKind::Macro: {
    const int index = find_named_index(profile.macros, output.macro);
    if (index < 0 || macro_index[static_cast<size_t>(index)] < 0) {
      *reason = "no such macro";
      return false;
    }
    dst->macro = static_cast<uint8_t>(macro_index[static_cast<size_t>(index)]);
    return true;
  }
  }
  *reason = "unknown kind";
  return false;
}

}

bool IsValidSuspendKey(Input key) {
  return key == kInputNone || (key >= kKeyFirst && key <= kKeyLast) ||
         (key >= kMouseMiddle && key <= kMouseButtonLast);
}

LayerDef::LayerDef() : mouse{} {
  mouse.mode = MouseMode::Velocity;
  mouse.stick = 1;
  mouse.deadzone_shape = DeadzoneShape::Circular;
  mouse.invert = 0;
  mouse.sensitivity_x100 = 100;
  mouse.yx_ratio_x100 = 100;
  mouse.exponent_x100 = 100;
  mouse.deadzone_x1000 = 100;
  mouse.outer_x1000 = 1000;
  mouse.smoothing_ms = 12;
  mouse.boost_x100 = 100;
  mouse.position_range = 400;
  mouse.spring_per_s_x10 = 30;
}

Profile DefaultProfile() {
  auto make_binding =
      [](const char *input, std::initializer_list<const char *> outputs) {
        BindingDef binding;
        ParseInput(input, &binding.input);
        for (const char *output_name : outputs) {
          OutputDef output;
          ParseOutput(output_name, &output);
          binding.outputs.push_back(output);
        }
        return binding;
      };

  Profile profile;
  profile.name = "Default";
  LayerDef base;
  base.name = "base";
  base.bindings = {
      make_binding("key:W", {"axis:ly-"}),
      make_binding("key:S", {"axis:ly+"}),
      make_binding("key:A", {"axis:lx-"}),
      make_binding("key:D", {"axis:lx+"}),
      make_binding("mouse:left", {"trigger:r2"}),
      make_binding("mouse:right", {"trigger:l2", "layer:hold"}),
      make_binding("key:Space", {"pad:cross"}),
      make_binding("key:C", {"pad:circle"}),
      make_binding("key:R", {"pad:square"}),
      make_binding("key:E", {"pad:triangle"}),
      make_binding("key:Q", {"pad:l1"}),
      make_binding("key:G", {"pad:r1"}),
      make_binding("key:LShift", {"pad:l3"}),
      make_binding("key:V", {"pad:r3"}),
      make_binding("mouse:middle", {"pad:r3"}),
      make_binding("key:1", {"pad:up"}),
      make_binding("key:2", {"pad:right"}),
      make_binding("key:3", {"pad:down"}),
      make_binding("key:4", {"pad:left"}),
      make_binding("key:Escape", {"pad:options"}),
      make_binding("key:Tab", {"pad:touchpad"}),
  };
  for (BindingDef &binding : base.bindings)
    for (OutputDef &output : binding.outputs)
      if (output.kind == OutputKind::LayerHold) output.layer = "aim";

  LayerDef aim;
  aim.name = "aim";
  aim.mouse.sensitivity_x100 = 50;

  profile.layers = {base, aim};
  return profile;
}

void Validate(Profile &profile, Warnings *warnings) {
  truncate_field(profile.name, kMaxProfileNameBytes, "profile name", warnings);
  clamp_field(profile.trigger_button_threshold, 0, 255, "profile",
              "trigger threshold", warnings);

  if (profile.layers.empty()) {
    profile.layers.emplace_back();
    profile.layers.back().name = "base";
    Warn(warnings, "profile had no layers, added 'base'");
  }
  make_names_unique(profile.layers, "layer", kMaxLayerNameBytes, warnings);
  make_names_unique(profile.macros, "macro", kMaxMacroNameBytes, warnings);

  for (MacroDef &macro : profile.macros) {
    for (MacroStep &step : macro.steps) {
      step.buttons &= kAllButtons;
      clamp_field(step.duration_ms, 16, 10000, "macro '" + macro.name + "'",
                  "step duration", warnings);
    }
  }

  for (size_t layer_index = 0; layer_index < profile.layers.size();
       ++layer_index) {
    LayerDef &layer = profile.layers[layer_index];
    const std::string where = "layer '" + layer.name + "'";
    if (layer_index == 0 && layer.mouse_inherit) {
      layer.mouse_inherit = false;
      Warn(warnings, where + ": base layer cannot inherit the mouse");
    }
    validate_mouse(layer.mouse, where, warnings);
    clamp_field(layer.opposing, 0, static_cast<long>(Opposing::FirstWins), where,
                "opposing keys", warnings);

    for (size_t binding_index = 0; binding_index < layer.bindings.size();) {
      BindingDef &binding = layer.bindings[binding_index];
      if (!binding.raw.empty()) {
        ++binding_index;
        continue;
      }
      const std::string location = binding_location(layer, binding);
      std::string reason;
      if (!validate_modifiers(binding, &reason)) {
        Warn(warnings, location + ": " + reason + ", binding dropped");
        layer.bindings.erase(layer.bindings.begin() +
                             static_cast<long>(binding_index));
        continue;
      }
      truncate_field(binding.label, kMaxLabelBytes, location + " label",
                     warnings);
      clamp_field(binding.gesture, 0, static_cast<long>(Gesture::Release),
                  location, "gesture", warnings);
      clamp_field(binding.mode, 0, static_cast<long>(Mode::Pulse), location,
                  "mode", warnings);
      clamp_field(binding.turbo_hz, 1, 30, location, "turbo rate", warnings);
      clamp_field(binding.turbo_duty, 10, 90, location, "turbo duty", warnings);
      clamp_field(binding.tap_ms, 50, 2000, location, "tap time", warnings);
      clamp_field(binding.long_ms, 100, 5000, location, "long-press time",
                  warnings);
      clamp_field(binding.double_ms, 100, 2000, location, "double-tap time",
                  warnings);
      clamp_field(binding.pulse_ms, 16, 2000, location, "pulse time",
                  warnings);
      for (OutputDef &output : binding.outputs)
        validate_output(output, location, warnings);
      ++binding_index;
    }
  }
}

bool Compile(const Profile &input, ProfileBlob *out, Input suspend_key,
             Warnings *warnings) {
  if (!out) return false;
  Profile profile = input;
  Validate(profile, warnings);

  memset(out, 0, sizeof(*out));
  out->magic = kBlobMagic;
  out->version = kBlobVersion;
  out->size = static_cast<uint16_t>(sizeof(ProfileBlob));
  out->enabled = static_cast<uint8_t>(profile.enabled);
  out->suspend_key = suspend_key;
  out->trigger_button_threshold = profile.trigger_button_threshold;
  out->merge_real_pad = static_cast<uint8_t>(profile.merge_real_pad);

  if (profile.layers.size() > static_cast<size_t>(kMaxLayers))
    Warn(warnings,
         std::to_string(profile.layers.size() - kMaxLayers) +
             " layers over the limit of " + std::to_string(kMaxLayers) +
             " skipped");
  const int layer_count = static_cast<int>(
      profile.layers.size() < static_cast<size_t>(kMaxLayers)
          ? profile.layers.size()
          : static_cast<size_t>(kMaxLayers));
  out->layer_count = static_cast<uint8_t>(layer_count);
  for (int layer_index = 0; layer_index < layer_count; ++layer_index) {
    const LayerDef &layer = profile.layers[static_cast<size_t>(layer_index)];
    Layer &packed = out->layers[layer_index];
    memcpy(packed.name, layer.name.data(), layer.name.size());
    packed.mouse = layer.mouse;
    packed.mouse_inherit = static_cast<uint8_t>(layer.mouse_inherit);
    packed.opposing = layer.opposing;
    packed.mouse_digital_threshold = layer.mouse_digital_threshold;
  }

  std::vector<int> macro_index(profile.macros.size(), -1);
  for (size_t macro_pos = 0; macro_pos < profile.macros.size(); ++macro_pos) {
    const MacroDef &macro = profile.macros[macro_pos];
    const std::string where = "macro '" + macro.name + "'";
    if (macro.steps.empty()) {
      Warn(warnings, where + ": no steps, skipped");
      continue;
    }
    if (out->macro_count == kMaxMacros ||
        out->macro_step_count + macro.steps.size() >
            static_cast<size_t>(kMaxMacroSteps)) {
      Warn(warnings, where + ": over the limit of " +
                         std::to_string(kMaxMacros) + " macros / " +
                         std::to_string(kMaxMacroSteps) + " steps, skipped");
      continue;
    }
    Macro &packed = out->macros[out->macro_count];
    packed.first_step = out->macro_step_count;
    packed.step_count = static_cast<uint16_t>(macro.steps.size());
    packed.repeat_while_held = static_cast<uint8_t>(macro.repeat_while_held);
    memcpy(&out->macro_steps[out->macro_step_count], macro.steps.data(),
           macro.steps.size() * sizeof(MacroStep));
    out->macro_step_count = static_cast<uint16_t>(
        out->macro_step_count + macro.steps.size());
    macro_index[macro_pos] = out->macro_count++;
  }

  for (int layer_index = 0; layer_index < layer_count; ++layer_index) {
    const LayerDef &layer = profile.layers[static_cast<size_t>(layer_index)];
    for (size_t binding_index = 0; binding_index < layer.bindings.size();
         ++binding_index) {
      const BindingDef &binding = layer.bindings[binding_index];
      const std::string where = binding_location(layer, binding);
      if (!binding.raw.empty()) {
        Warn(warnings, where + ": unknown to this HEN, skipped");
        continue;
      }
      if (!is_valid_input(binding.input)) {
        Warn(warnings, where + ": no input yet, skipped");
        continue;
      }
      if (suspend_key != kInputNone &&
          (binding.input == suspend_key ||
           binding.modifiers[0] == suspend_key ||
           binding.modifiers[1] == suspend_key)) {
        Warn(warnings, where + ": uses the suspend key, skipped");
        continue;
      }
      bool shadowed = false;
      for (size_t later = binding_index + 1;
           later < layer.bindings.size() && !shadowed; ++later) {
        shadowed = layer.bindings[later].raw.empty() &&
                   same_trigger(binding, layer.bindings[later]);
      }
      if (shadowed) {
        Warn(warnings, where + ": bound twice, first skipped");
        continue;
      }

      Binding packed{};
      packed.input = binding.input;
      memcpy(packed.modifiers, binding.modifiers, sizeof(packed.modifiers));
      packed.layer = static_cast<uint8_t>(layer_index);
      packed.gesture = binding.gesture;
      packed.mode = binding.mode;
      packed.turbo_hz = binding.turbo_hz;
      packed.turbo_duty = binding.turbo_duty;
      packed.tap_ms = binding.tap_ms;
      packed.long_ms = binding.long_ms;
      packed.double_ms = binding.double_ms;
      packed.pulse_ms = binding.pulse_ms;
      for (const OutputDef &output : binding.outputs) {
        if (packed.output_count == kMaxOutputsPerBinding) {
          Warn(warnings, where + ": more than " +
                             std::to_string(kMaxOutputsPerBinding) +
                             " outputs, rest skipped");
          break;
        }
        const char *reason = "";
        if (pack_output(output, layer_count, profile, macro_index,
                        &packed.outputs[packed.output_count], &reason)) {
          ++packed.output_count;
        } else {
          Warn(warnings, where + ": output " + OutputName(output) + " " +
                             reason + ", skipped");
        }
      }
      if (packed.output_count == 0) {
        Warn(warnings, where + ": no outputs, skipped");
        continue;
      }
      if (out->binding_count == kMaxBindings) {
        Warn(warnings, where + ": over the limit of " +
                           std::to_string(kMaxBindings) + " bindings, skipped");
        continue;
      }
      out->bindings[out->binding_count++] = packed;
    }
  }
  return true;
}

}
