#include <aniketos/fs.h>
#include <aniketos/kbm_names.hpp>
#include <aniketos/kbm_store.hpp>

#include "onion_cjson.hpp"

#include <algorithm>
#include <dirent.h>
#include <errno.h>
#include <limits>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

namespace aniketos::kbm {
namespace {

using onion_cjson::item;
using onion_cjson::string_item;

constexpr double kUnit = 32767.0;

template <typename T>
void get_num(const cJSON *object, const char *key, T &dst,
             double scale = 1.0) {
  const cJSON *value = item(object, key);
  if (!cJSON_IsNumber(value)) return;
  const double scaled = round(value->valuedouble * scale);
  const double lo = static_cast<double>(std::numeric_limits<T>::min());
  const double hi = static_cast<double>(std::numeric_limits<T>::max());
  dst = static_cast<T>(std::clamp(scaled, lo, hi));
}

void get_bool(const cJSON *object, const char *key, bool &dst) {
  const cJSON *value = item(object, key);
  if (cJSON_IsBool(value) || cJSON_IsNumber(value))
    dst = onion_cjson::bool_value(value);
}

void get_str(const cJSON *object, const char *key, std::string &dst) {
  if (const char *value = string_item(object, key)) dst = value;
}

template <typename E>
bool get_enum(const cJSON *object, const char *key,
              bool (*parse)(const char *, E *), E &dst,
              const std::string &where, Warnings *warnings) {
  const char *text = string_item(object, key);
  if (!text || parse(text, &dst)) return true;
  Warn(warnings, where + ": unknown " + key + " '" + text + "'");
  return false;
}

double frac(double value, double scale) {
  return round(value / scale * 100000.0) / 100000.0;
}

std::string raw_json(const cJSON *node) {
  return onion_cjson::Printed(node).str();
}

bool is_unset(const char *value) { return !value || !*value; }

void parse_output(const cJSON *node, OutputDef *out,
                  const std::string &where, Warnings *warnings) {
  const char *name =
      cJSON_IsString(node) ? node->valuestring : string_item(node, "out");
  if (!name || !ParseOutput(name, out)) {
    Warn(warnings, where + ": unknown output '" + (name ? name : "") +
                       "', kept as is");
    out->raw = raw_json(node);
    return;
  }
  if (!cJSON_IsObject(node)) return;
  const cJSON *value = item(node, "value");
  if (cJSON_IsNumber(value)) {
    double scaled = fabs(value->valuedouble) * kUnit;
    if (out->kind == OutputKind::AxisDirection && out->value < 0)
      scaled = -scaled;
    scaled = round(scaled);
    out->value = static_cast<int16_t>(
        scaled > 32767 ? 32767 : scaled < -32767 ? -32767 : scaled);
  }
  get_num(node, "rise_ms", out->ramp.rise_ms);
  get_num(node, "fall_ms", out->ramp.fall_ms);
  get_num(node, "curve", out->ramp.curve_x100, 100.0);
  get_str(node, "layer", out->layer);
  get_str(node, "macro", out->macro);
}

void parse_binding(const cJSON *node, BindingDef *out,
                   const std::string &layer_where, Warnings *warnings) {
  if (!cJSON_IsObject(node)) {
    out->raw = raw_json(node);
    Warn(warnings, layer_where + " binding: not an object, kept as is");
    return;
  }
  const char *input_name = string_item(node, "input");
  const std::string where =
      layer_where + " " + (is_unset(input_name) ? "binding" : input_name);
  bool known = is_unset(input_name) || ParseInput(input_name, &out->input);
  if (!known) Warn(warnings, where + ": unknown input");
  int modifier_count = 0;
  const cJSON *modifiers_node = item(node, "modifiers");
  if (cJSON_IsArray(modifiers_node)) {
    const cJSON *modifier_node = nullptr;
    cJSON_ArrayForEach(modifier_node, modifiers_node) {
      Input modifier = kInputNone;
      if (!cJSON_IsString(modifier_node) ||
          !ParseInput(modifier_node->valuestring, &modifier) ||
          modifier_count == kMaxModifiers) {
        Warn(warnings, where + ": unknown modifier");
        known = false;
        break;
      }
      out->modifiers[modifier_count++] = modifier;
    }
  }
  known =
      get_enum(node, "gesture", ParseGesture, out->gesture, where, warnings) &&
      known;
  known = get_enum(node, "mode", ParseMode, out->mode, where, warnings) &&
          known;
  if (!known) {
    Warn(warnings, where + ": binding kept as is, not used");
    out->raw = raw_json(node);
    return;
  }
  get_num(node, "turbo_hz", out->turbo_hz);
  get_num(node, "turbo_duty", out->turbo_duty);
  get_num(node, "tap_ms", out->tap_ms);
  get_num(node, "long_ms", out->long_ms);
  get_num(node, "double_ms", out->double_ms);
  get_num(node, "pulse_ms", out->pulse_ms);
  get_str(node, "label", out->label);
  const cJSON *outputs_node = item(node, "outputs");
  if (cJSON_IsArray(outputs_node)) {
    const cJSON *output_node = nullptr;
    cJSON_ArrayForEach(output_node, outputs_node) {
      OutputDef output;
      parse_output(output_node, &output, where, warnings);
      out->outputs.push_back(output);
    }
  }
}

void parse_mouse(const cJSON *node, MouseParams &mouse, bool &inherit,
                 const std::string &where, Warnings *warnings) {
  if (!cJSON_IsObject(node)) return;
  get_bool(node, "inherit", inherit);
  get_enum(node, "mode", ParseMouseMode, mouse.mode, where, warnings);
  if (const char *stick = string_item(node, "stick")) {
    if (strcasecmp(stick, "left") == 0)
      mouse.stick = 0;
    else if (strcasecmp(stick, "right") == 0)
      mouse.stick = 1;
    else
      Warn(warnings, where + ": unknown stick '" + stick + "'");
  }
  get_enum(node, "deadzone_shape", ParseDeadzoneShape, mouse.deadzone_shape,
           where, warnings);
  bool invert_x = mouse.invert & 1;
  bool invert_y = mouse.invert & 2;
  get_bool(node, "invert_x", invert_x);
  get_bool(node, "invert_y", invert_y);
  mouse.invert = static_cast<uint8_t>((invert_x ? 1 : 0) | (invert_y ? 2 : 0));
  get_num(node, "sensitivity", mouse.sensitivity_x100, 100.0);
  get_num(node, "yx_ratio", mouse.yx_ratio_x100, 100.0);
  get_num(node, "exponent", mouse.exponent_x100, 100.0);
  get_num(node, "deadzone", mouse.deadzone_x1000, 1000.0);
  get_num(node, "outer", mouse.outer_x1000, 1000.0);
  get_num(node, "smoothing_ms", mouse.smoothing_ms);
  get_num(node, "boost", mouse.boost_x100, 100.0);
  get_num(node, "position_range", mouse.position_range);
  get_num(node, "spring_per_s", mouse.spring_per_s_x10, 10.0);
}

cJSON *mouse_json(const MouseParams &mouse, bool inherit) {
  cJSON *node = cJSON_CreateObject();
  cJSON_AddBoolToObject(node, "inherit", inherit);
  cJSON_AddStringToObject(node, "mode", MouseModeName(mouse.mode));
  cJSON_AddStringToObject(node, "stick", mouse.stick ? "right" : "left");
  cJSON_AddStringToObject(node, "deadzone_shape",
                          DeadzoneShapeName(mouse.deadzone_shape));
  cJSON_AddBoolToObject(node, "invert_x", mouse.invert & 1);
  cJSON_AddBoolToObject(node, "invert_y", mouse.invert & 2);
  cJSON_AddNumberToObject(node, "sensitivity",
                          frac(mouse.sensitivity_x100, 100.0));
  cJSON_AddNumberToObject(node, "yx_ratio",
                          frac(mouse.yx_ratio_x100, 100.0));
  cJSON_AddNumberToObject(node, "exponent",
                          frac(mouse.exponent_x100, 100.0));
  cJSON_AddNumberToObject(node, "deadzone",
                          frac(mouse.deadzone_x1000, 1000.0));
  cJSON_AddNumberToObject(node, "outer", frac(mouse.outer_x1000, 1000.0));
  cJSON_AddNumberToObject(node, "smoothing_ms", mouse.smoothing_ms);
  cJSON_AddNumberToObject(node, "boost", frac(mouse.boost_x100, 100.0));
  cJSON_AddNumberToObject(node, "position_range", mouse.position_range);
  cJSON_AddNumberToObject(node, "spring_per_s",
                          frac(mouse.spring_per_s_x10, 10.0));
  return node;
}

cJSON *output_json(const OutputDef &output) {
  if (!output.raw.empty()) return cJSON_Parse(output.raw.c_str());
  cJSON *node = cJSON_CreateObject();
  cJSON_AddStringToObject(node, "out", OutputName(output).c_str());
  switch (output.kind) {
  case OutputKind::AxisDirection:
  case OutputKind::Trigger: {
    const int magnitude = output.value < 0 ? -output.value : output.value;
    cJSON_AddNumberToObject(node, "value", frac(magnitude, kUnit));
    cJSON_AddNumberToObject(node, "rise_ms", output.ramp.rise_ms);
    cJSON_AddNumberToObject(node, "fall_ms", output.ramp.fall_ms);
    cJSON_AddNumberToObject(node, "curve",
                            frac(output.ramp.curve_x100, 100.0));
    break;
  }
  case OutputKind::StickScale:
    cJSON_AddNumberToObject(node, "value", frac(output.value, kUnit));
    break;
  case OutputKind::LayerHold:
  case OutputKind::LayerToggle:
    cJSON_AddStringToObject(node, "layer", output.layer.c_str());
    break;
  case OutputKind::Macro:
    cJSON_AddStringToObject(node, "macro", output.macro.c_str());
    break;
  default:
    break;
  }
  return node;
}

cJSON *binding_json(const BindingDef &binding) {
  if (!binding.raw.empty()) return cJSON_Parse(binding.raw.c_str());
  cJSON *node = cJSON_CreateObject();
  cJSON_AddStringToObject(node, "input", InputName(binding.input).c_str());
  bool has_modifier = false;
  for (Input modifier : binding.modifiers)
    has_modifier = has_modifier || modifier != kInputNone;
  if (has_modifier) {
    cJSON *modifiers = cJSON_AddArrayToObject(node, "modifiers");
    for (Input modifier : binding.modifiers)
      if (modifier != kInputNone)
        cJSON_AddItemToArray(
            modifiers, cJSON_CreateString(InputName(modifier).c_str()));
  }
  if (!binding.label.empty())
    cJSON_AddStringToObject(node, "label", binding.label.c_str());
  cJSON_AddStringToObject(node, "gesture", GestureName(binding.gesture));
  cJSON_AddStringToObject(node, "mode", ModeName(binding.mode));
  cJSON_AddNumberToObject(node, "turbo_hz", binding.turbo_hz);
  cJSON_AddNumberToObject(node, "turbo_duty", binding.turbo_duty);
  cJSON_AddNumberToObject(node, "tap_ms", binding.tap_ms);
  cJSON_AddNumberToObject(node, "long_ms", binding.long_ms);
  cJSON_AddNumberToObject(node, "double_ms", binding.double_ms);
  cJSON_AddNumberToObject(node, "pulse_ms", binding.pulse_ms);
  cJSON *outputs = cJSON_AddArrayToObject(node, "outputs");
  for (const OutputDef &output : binding.outputs)
    if (cJSON *output_node = output_json(output))
      cJSON_AddItemToArray(outputs, output_node);
  return node;
}

constexpr const char *kAxisKeys[4] = {"lx", "ly", "rx", "ry"};

bool read_file(const std::string &path, std::string *out, std::string *error) {
  FILE *file = fopen(path.c_str(), "rb");
  if (!file) {
    if (error && errno != ENOENT) *error = path + ": " + strerror(errno);
    return false;
  }
  out->clear();
  char buffer[4096];
  size_t count;
  while ((count = fread(buffer, 1, sizeof(buffer), file)) > 0) {
    out->append(buffer, count);
    if (out->size() > kMaxProfileFileSize) {
      fclose(file);
      if (error) *error = path + ": larger than 1 MiB";
      return false;
    }
  }
  const bool failed = ferror(file) != 0;
  if (failed && error) *error = path + ": " + strerror(errno);
  fclose(file);
  return !failed;
}

bool write_file(const std::string &path, const std::string &text) {
  if (text.empty()) return false;
  const size_t slash = path.rfind('/');
  if (slash != std::string::npos && slash > 0 &&
      !mkdir_tree(path.substr(0, slash).c_str()))
    return false;
  return write_file_atomic(path.c_str(), text.data(), text.size());
}

std::string settings_path(const std::string &root) {
  return root + "/settings.json";
}

}

bool ProfileFromJson(const char *text, size_t length, Profile *out,
                     Warnings *warnings, std::string *error) {
  if (!out) return false;
  onion_cjson::Root root(text, length);
  if (!root || !cJSON_IsObject(root.get())) {
    if (error) *error = "not a JSON object";
    return false;
  }
  const cJSON *json = root.get();
  const int schema = onion_cjson::int_item(json, "schema", kProfileSchema);
  if (schema > kProfileSchema) {
    if (error)
      *error =
          "profile schema " + std::to_string(schema) + " needs a newer HEN";
    return false;
  }

  Profile profile;
  get_str(json, "name", profile.name);
  get_bool(json, "enabled", profile.enabled);
  get_bool(json, "merge_real_pad", profile.merge_real_pad);
  get_num(json, "trigger_button_threshold", profile.trigger_button_threshold);

  const cJSON *layers_node = item(json, "layers");
  if (cJSON_IsArray(layers_node)) {
    const cJSON *layer_node = nullptr;
    cJSON_ArrayForEach(layer_node, layers_node) {
      if (!cJSON_IsObject(layer_node)) {
        Warn(warnings, "layer entry is not an object, skipped");
        continue;
      }
      LayerDef layer;
      get_str(layer_node, "name", layer.name);
      const std::string where = "layer '" + layer.name + "'";
      parse_mouse(item(layer_node, "mouse"), layer.mouse,
                  layer.mouse_inherit, where, warnings);
      get_enum(layer_node, "opposing", ParseOpposing, layer.opposing, where,
               warnings);
      get_num(layer_node, "mouse_digital_threshold",
              layer.mouse_digital_threshold);
      const cJSON *bindings_node = item(layer_node, "bindings");
      if (cJSON_IsArray(bindings_node)) {
        const cJSON *binding_node = nullptr;
        cJSON_ArrayForEach(binding_node, bindings_node) {
          BindingDef binding;
          parse_binding(binding_node, &binding, where, warnings);
          layer.bindings.push_back(binding);
        }
      }
      profile.layers.push_back(layer);
    }
  }

  const cJSON *macros_node = item(json, "macros");
  if (cJSON_IsArray(macros_node)) {
    const cJSON *macro_node = nullptr;
    cJSON_ArrayForEach(macro_node, macros_node) {
      if (!cJSON_IsObject(macro_node)) {
        Warn(warnings, "macro entry is not an object, skipped");
        continue;
      }
      MacroDef macro;
      get_str(macro_node, "name", macro.name);
      get_bool(macro_node, "repeat_while_held", macro.repeat_while_held);
      const cJSON *steps_node = item(macro_node, "steps");
      if (cJSON_IsArray(steps_node)) {
        const cJSON *step_node = nullptr;
        cJSON_ArrayForEach(step_node, steps_node) {
          if (!cJSON_IsObject(step_node)) {
            Warn(warnings, "macro '" + macro.name +
                               "': step is not an object, skipped");
            continue;
          }
          MacroStep step{};
          for (int16_t &axis : step.axes) axis = INT16_MIN;
          step.duration_ms = 60;
          const char *buttons = string_item(step_node, "buttons");
          if (buttons && *buttons && !ParseButtons(buttons, &step.buttons))
            Warn(warnings, "macro '" + macro.name +
                               "': unknown buttons '" + buttons + "'");
          for (int axis_index = 0; axis_index < 4; ++axis_index) {
            if (cJSON_IsNumber(item(step_node, kAxisKeys[axis_index]))) {
              get_num(step_node, kAxisKeys[axis_index],
                      step.axes[axis_index], kUnit);
              if (step.axes[axis_index] == INT16_MIN)
                step.axes[axis_index] = -32767;
            }
          }
          get_num(step_node, "l2", step.l2);
          get_num(step_node, "r2", step.r2);
          get_num(step_node, "ms", step.duration_ms);
          macro.steps.push_back(step);
        }
      }
      profile.macros.push_back(macro);
    }
  }

  Validate(profile, warnings);
  *out = profile;
  return true;
}

std::string ProfileToJson(const Profile &profile) {
  cJSON *root = cJSON_CreateObject();
  cJSON_AddNumberToObject(root, "schema", kProfileSchema);
  cJSON_AddStringToObject(root, "name", profile.name.c_str());
  cJSON_AddBoolToObject(root, "enabled", profile.enabled);
  cJSON_AddBoolToObject(root, "merge_real_pad", profile.merge_real_pad);
  cJSON_AddNumberToObject(root, "trigger_button_threshold",
                          profile.trigger_button_threshold);
  cJSON *layers = cJSON_AddArrayToObject(root, "layers");
  for (const LayerDef &layer : profile.layers) {
    cJSON *layer_node = cJSON_CreateObject();
    cJSON_AddStringToObject(layer_node, "name", layer.name.c_str());
    cJSON_AddItemToObject(layer_node, "mouse",
                          mouse_json(layer.mouse, layer.mouse_inherit));
    cJSON_AddStringToObject(layer_node, "opposing",
                            OpposingName(layer.opposing));
    cJSON_AddNumberToObject(layer_node, "mouse_digital_threshold",
                            layer.mouse_digital_threshold);
    cJSON *bindings = cJSON_AddArrayToObject(layer_node, "bindings");
    for (const BindingDef &binding : layer.bindings)
      if (cJSON *binding_node = binding_json(binding))
        cJSON_AddItemToArray(bindings, binding_node);
    cJSON_AddItemToArray(layers, layer_node);
  }
  cJSON *macros = cJSON_AddArrayToObject(root, "macros");
  for (const MacroDef &macro : profile.macros) {
    cJSON *macro_node = cJSON_CreateObject();
    cJSON_AddStringToObject(macro_node, "name", macro.name.c_str());
    cJSON_AddBoolToObject(macro_node, "repeat_while_held",
                          macro.repeat_while_held);
    cJSON *steps = cJSON_AddArrayToObject(macro_node, "steps");
    for (const MacroStep &step : macro.steps) {
      cJSON *step_node = cJSON_CreateObject();
      cJSON_AddNumberToObject(step_node, "ms", step.duration_ms);
      if (step.buttons)
        cJSON_AddStringToObject(step_node, "buttons",
                                ButtonsName(step.buttons).c_str());
      for (int axis_index = 0; axis_index < 4; ++axis_index)
        if (step.axes[axis_index] != INT16_MIN)
          cJSON_AddNumberToObject(step_node, kAxisKeys[axis_index],
                                  frac(step.axes[axis_index], kUnit));
      if (step.l2) cJSON_AddNumberToObject(step_node, "l2", step.l2);
      if (step.r2) cJSON_AddNumberToObject(step_node, "r2", step.r2);
      cJSON_AddItemToArray(steps, step_node);
    }
    cJSON_AddItemToArray(macros, macro_node);
  }
  return onion_cjson::print_owned(root, true);
}

bool SettingsFromJson(const char *text, size_t length, Settings *out,
                      Warnings *warnings) {
  onion_cjson::Root root(text, length);
  if (!out || !root || !cJSON_IsObject(root.get())) return false;
  Settings settings;
  get_bool(root.get(), "enabled", settings.enabled);
  if (const char *name = string_item(root.get(), "suspend_key")) {
    Input key = kInputNone;
    if (strcasecmp(name, "none") == 0)
      settings.suspend_key = kInputNone;
    else if (ParseInput(name, &key) && IsValidSuspendKey(key))
      settings.suspend_key = key;
    else
      Warn(warnings, std::string("suspend key '") + name +
                         "' refused, using " + InputName(kDefaultSuspendKey));
  }
  *out = settings;
  return true;
}

std::string SettingsToJson(const Settings &settings) {
  cJSON *root = cJSON_CreateObject();
  cJSON_AddNumberToObject(root, "schema", kProfileSchema);
  cJSON_AddBoolToObject(root, "enabled", settings.enabled);
  cJSON_AddStringToObject(
      root, "suspend_key",
      settings.suspend_key == kInputNone
          ? "none"
          : InputName(settings.suspend_key).c_str());
  return onion_cjson::print_owned(root, true);
}

bool IsValidTitleId(const std::string &id) {
  if (id.empty() || id.size() > 16) return false;
  for (char c : id)
    if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_'))
      return false;
  return true;
}

std::string TitleProfilePath(const std::string &root, const std::string &id) {
  return IsValidTitleId(id) ? root + "/titles/" + id + ".json"
                            : std::string();
}

std::string DefaultProfilePath(const std::string &root) {
  return root + "/default.json";
}

bool LoadProfile(const std::string &path, Profile *out, Warnings *warnings,
                 std::string *error) {
  std::string text;
  if (!read_file(path, &text, error)) return false;
  std::string parse_error;
  if (!ProfileFromJson(text.data(), text.size(), out, warnings, &parse_error)) {
    if (error) *error = path + ": " + parse_error;
    return false;
  }
  return true;
}

bool SaveProfile(const std::string &path, const Profile &profile) {
  const std::string text = ProfileToJson(profile);
  return !path.empty() && text.size() <= kMaxProfileFileSize &&
         write_file(path, text);
}

bool DeleteProfile(const std::string &path) {
  return !path.empty() && (unlink(path.c_str()) == 0 || errno == ENOENT);
}

Profile ResolveProfile(const std::string &root, const std::string &title_id,
                       Warnings *warnings) {
  Profile profile;
  for (const std::string &path :
       {TitleProfilePath(root, title_id), DefaultProfilePath(root)}) {
    if (path.empty()) continue;
    std::string error;
    if (LoadProfile(path, &profile, warnings, &error)) return profile;
    if (!error.empty()) Warn(warnings, error);
  }
  return DefaultProfile();
}

bool TitleEnabled(const std::string &root, const std::string &title_id) {
  Profile profile;
  for (const std::string &path :
       {TitleProfilePath(root, title_id), DefaultProfilePath(root)})
    if (!path.empty() && LoadProfile(path, &profile)) return profile.enabled;
  return DefaultProfile().enabled;
}

std::vector<std::string> ListTitleProfiles(const std::string &root) {
  std::vector<std::string> ids;
  DIR *dir = opendir((root + "/titles").c_str());
  if (!dir) return ids;
  constexpr size_t kExtensionSize = 5;
  while (const dirent *entry = readdir(dir)) {
    const std::string name = entry->d_name;
    if (name.size() <= kExtensionSize ||
        name.compare(name.size() - kExtensionSize, kExtensionSize, ".json") !=
            0)
      continue;
    const std::string id = name.substr(0, name.size() - kExtensionSize);
    if (IsValidTitleId(id)) ids.push_back(id);
  }
  closedir(dir);
  std::sort(ids.begin(), ids.end());
  return ids;
}

Settings LoadSettings(const std::string &root, Warnings *warnings) {
  Settings settings;
  std::string text;
  if (read_file(settings_path(root), &text, nullptr))
    SettingsFromJson(text.data(), text.size(), &settings, warnings);
  return settings;
}

bool SaveSettings(const std::string &root, const Settings &settings) {
  return write_file(settings_path(root), SettingsToJson(settings));
}

}
