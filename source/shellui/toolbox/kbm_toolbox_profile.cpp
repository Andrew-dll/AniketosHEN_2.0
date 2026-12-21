/* Copyright (C) 2026 AniketosHEN */
#include "kbm_toolbox_internal.hpp"

#include "hooked_funcs.hpp"

#include <msg.hpp>
#include <aniketos/ipc_client.hpp>

#include <pthread.h>

#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <limits>
#include <type_traits>
#include <utility>

namespace kbm_toolbox {

Edit s_edit;
Path s_deleted;

namespace {

constexpr const char *kStepAxes[] = {"lx", "ly", "rx", "ry"};

std::string profile_path(const std::string &title) {
  return title == "default" ? kb::DefaultProfilePath(kRoot)
                            : kb::TitleProfilePath(kRoot, title);
}

template <typename V> bool valid_index(const V &items, int index) {
  return index < 0 || static_cast<size_t>(index) < items.size();
}

const PadName *pad_field(const std::string &name) {
  for (const PadName &pad : kPadNames)
    if (name == pad.field)
      return &pad;
  return nullptr;
}

template <typename F> bool visit_number(const Path &path, F &&fn) {
  const std::string &name = path.word;
  if (path.step >= 0) {
    if (name == "dur")
      return fn(step(path).duration_ms), true;
    return false;
  }
  if (path.macro >= 0) {
    if (name == "repeat")
      return fn(macro(path).repeat_while_held), true;
    return false;
  }
  if (path.output >= 0) {
    kb::OutputDef &out = output(path);
    if (name == "trg")
      return fn(out.trigger), true;
    if (name == "stick")
      return fn(out.axis), true;
    if (name == "rise")
      return fn(out.ramp.rise_ms), true;
    if (name == "fall")
      return fn(out.ramp.fall_ms), true;
    if (name == "rcurve")
      return fn(out.ramp.curve_x100), true;
    return false;
  }
  if (path.binding >= 0) {
    kb::BindingDef &bind = binding(path);
    if (name == "gesture")
      return fn(bind.gesture), true;
    if (name == "mode")
      return fn(bind.mode), true;
    if (name == "hz")
      return fn(bind.turbo_hz), true;
    if (name == "duty")
      return fn(bind.turbo_duty), true;
    if (name == "tap")
      return fn(bind.tap_ms), true;
    if (name == "long")
      return fn(bind.long_ms), true;
    if (name == "double")
      return fn(bind.double_ms), true;
    if (name == "pulse")
      return fn(bind.pulse_ms), true;
    return false;
  }
  if (path.layer >= 0) {
    kb::LayerDef &lay = layer(path);
    kb::MouseParams &mouse = lay.mouse;
    if (name == "inherit")
      return fn(lay.mouse_inherit), true;
    if (name == "socd")
      return fn(lay.opposing), true;
    if (name == "move")
      return fn(lay.mouse_digital_threshold), true;
    if (name == "mmode")
      return fn(mouse.mode), true;
    if (name == "mstick")
      return fn(mouse.stick), true;
    if (name == "sens")
      return fn(mouse.sensitivity_x100), true;
    if (name == "yx")
      return fn(mouse.yx_ratio_x100), true;
    if (name == "expo")
      return fn(mouse.exponent_x100), true;
    if (name == "dz")
      return fn(mouse.deadzone_x1000), true;
    if (name == "shape")
      return fn(mouse.deadzone_shape), true;
    if (name == "outer")
      return fn(mouse.outer_x1000), true;
    if (name == "smooth")
      return fn(mouse.smoothing_ms), true;
    if (name == "boost")
      return fn(mouse.boost_x100), true;
    if (name == "range")
      return fn(mouse.position_range), true;
    if (name == "spring")
      return fn(mouse.spring_per_s_x10), true;
    return false;
  }
  if (name == "on")
    return fn(s_edit.profile.enabled), true;
  if (name == "merge")
    return fn(s_edit.profile.merge_real_pad), true;
  return false;
}

bool parse_long(const std::string &text, long lo, long hi, long *out) {
  char *end = nullptr;
  const long value = std::strtol(text.c_str(), &end, 10);
  if (end == text.c_str() || *end || value < lo || value > hi)
    return false;
  *out = value;
  return true;
}

template <typename V>
int find_named(const V &items, const std::string &name) {
  for (size_t i = 0; i < items.size(); ++i)
    if (items[i].name == name)
      return static_cast<int>(i);
  return -1;
}
int find_layer_index(const std::string &name) {
  return find_named(s_edit.profile.layers, name);
}
int find_macro_index(const std::string &name) {
  return find_named(s_edit.profile.macros, name);
}

bool is_layer_output(const kb::OutputDef &out) {
  return out.kind == kb::OutputKind::LayerHold ||
         out.kind == kb::OutputKind::LayerToggle;
}

bool clean_name(std::string name, std::string *out) {
  while (!name.empty() && name.back() == ' ')
    name.pop_back();
  while (!name.empty() && name.front() == ' ')
    name.erase(0, 1);
  if (name.empty() || name.size() > kb::kMaxMacroNameBytes ||
      !std::all_of(name.begin(), name.end(),
                   [](char c) { return c >= 0x20 && c < 0x7f; }))
    return false;
  *out = std::move(name);
  return true;
}

void rename_references(bool layer_refs, const std::string &from,
                       const std::string &to) {
  const auto refers = [layer_refs](const kb::OutputDef &out) {
    return layer_refs ? is_layer_output(out)
                      : out.kind == kb::OutputKind::Macro;
  };
  for (kb::LayerDef &lay : s_edit.profile.layers)
    for (kb::BindingDef &bind : lay.bindings) {
      for (kb::OutputDef &out : bind.outputs) {
        std::string &ref = layer_refs ? out.layer : out.macro;
        if (refers(out) && ref == from)
          ref = to;
      }
      if (to.empty())
        std::erase_if(bind.outputs, [&](const kb::OutputDef &out) {
          return refers(out) && (layer_refs ? out.layer : out.macro).empty();
        });
    }
}

kb::MacroStep new_step() {
  kb::MacroStep macro_step{};
  for (int16_t &axis : macro_step.axes)
    axis = INT16_MIN;
  macro_step.duration_ms = 100;
  return macro_step;
}

std::string unused_name(bool layers) {
  for (int i = 1;; ++i) {
    const std::string name =
        (layers ? "Layer " : "Macro ") + std::to_string(i);
    if ((layers ? find_layer_index(name) : find_macro_index(name)) < 0)
      return name;
  }
}

kb::Profile *editable(const Path &path) {
  if (path.title == "all" || path.title == "help")
    return nullptr;
  load(path.title);
  return s_edit.own && !under_deleted(path) && in_range(path)
             ? &s_edit.profile
             : nullptr;
}

bool add_output(const Path &path, const std::string &kind, Path *created) {
  if (path.output >= 0)
    return false;
  const kb::Profile &profile = s_edit.profile;
  kb::BindingDef &bind = binding(path);
  if (bind.outputs.size() >= static_cast<size_t>(kb::kMaxOutputsPerBinding))
    return false;
  kb::OutputDef out;
  if (kind == "button") {
    out.kind = kb::OutputKind::Button;
    out.buttons = kb::kPadCross;
  } else if (kind == "axis") {
    out.kind = kb::OutputKind::AxisDirection;
    out.axis = kb::kAxisLY;
    out.value = -32767;
  } else if (kind == "trigger") {
    out.kind = kb::OutputKind::Trigger;
    out.trigger = kb::kTriggerR2;
    out.value = 32767;
  } else if (kind == "layer") {
    out.kind = kb::OutputKind::LayerHold;
    if (profile.layers.size() > 1)
      out.layer = profile.layers[1].name;
  } else if (kind == "macro") {
    out.kind = kb::OutputKind::Macro;
    if (!profile.macros.empty())
      out.macro = profile.macros[0].name;
  } else if (kind == "scale") {
    out.kind = kb::OutputKind::StickScale;
    out.value = 16384;
  } else if (kind == "suspend") {
    out.kind = kb::OutputKind::MappingToggle;
  } else if (kind == "block") {
    out.kind = kb::OutputKind::None;
  } else {
    return false;
  }
  bind.outputs.push_back(std::move(out));
  *created = with(path, 'o', static_cast<int>(bind.outputs.size()) - 1);
  return true;
}

std::atomic<bool> s_reload_wanted{false};
std::atomic<bool> s_reload_running{false};

void request_reload();

void *reload_worker(void *) {
  while (s_reload_wanted.exchange(false)) {
    std::string reply;
    (void)IPC_Client::getInstance(false).IPCSendCommand(BREW_KBM_RELOAD, reply);
  }
  s_reload_running.store(false);
  if (s_reload_wanted.load())
    request_reload();
  return nullptr;
}

void request_reload() {
  s_reload_wanted.store(true);
  if (s_reload_running.exchange(true))
    return;
  pthread_t thread;
  if (pthread_create(&thread, nullptr, reload_worker, nullptr) == 0)
    pthread_detach(thread);
  else
    s_reload_running.store(false);
}

}

void load(const std::string &title) {
  if (s_edit.title == title)
    return;
  s_edit = {};
  s_edit.title = title;
  s_edit.own = kb::LoadProfile(profile_path(title), &s_edit.profile);
  if (!s_edit.own) {
    s_edit.own = title == "default";
    s_edit.profile =
        s_edit.own ? kb::DefaultProfile() : kb::ResolveProfile(kRoot, title);
  }
}

bool under_deleted(const Path &path) {
  if (s_deleted.title.empty() || s_deleted.title != path.title)
    return false;
  const std::pair<int, int> fields[] = {{s_deleted.layer, path.layer},
                                        {s_deleted.binding, path.binding},
                                        {s_deleted.output, path.output},
                                        {s_deleted.macro, path.macro},
                                        {s_deleted.step, path.step}};
  for (const auto &[deleted, value] : fields)
    if (deleted >= 0 && deleted != value)
      return false;
  return true;
}

bool in_range(const Path &path) {
  const kb::Profile &profile = s_edit.profile;
  return valid_index(profile.layers, path.layer) &&
         valid_index(profile.macros, path.macro) &&
         (path.binding < 0 ||
          (path.layer >= 0 && valid_index(layer(path).bindings, path.binding))) &&
         (path.output < 0 ||
          (path.binding >= 0 && valid_index(binding(path).outputs, path.output))) &&
         (path.step < 0 ||
          (path.macro >= 0 && valid_index(macro(path).steps, path.step)));
}

bool save(const Path &path) {
  if (path.title == "all")
    return true;
  if (!kb::SaveProfile(profile_path(path.title), s_edit.profile)) {
    notify("notify.kbm.save_failed");
    return false;
  }
  s_edit.own = true;
  request_reload();
  return true;
}

bool create_profile(const Path &path, bool from_template) {
  load(path.title);
  kb::Profile fresh;
  if (from_template) {
    fresh = kb::DefaultProfile();
  } else {
    fresh.layers.emplace_back();
    fresh.layers[0].name = "base";
  }
  fresh.name = game_name(path.title);
  s_edit.profile = std::move(fresh);
  s_edit.own = true;
  s_deleted = {};
  return save(path);
}

bool delete_profile(const Path &path) {
  const bool deleted = kb::DeleteProfile(profile_path(path.title));
  s_edit.title.clear();
  load(path.title);
  request_reload();
  return deleted;
}

bool add_item(const Path &path, const std::string &what, Path *created) {
  kb::Profile *profile = editable(path);
  if (!profile)
    return false;
  if (path.binding >= 0) {
    if (!add_output(path, what, created))
      return false;
  } else if (what == "layer" && path.layer < 0 && path.macro < 0) {
    if (profile->layers.size() >= static_cast<size_t>(kb::kMaxLayers))
      return false;
    kb::LayerDef new_layer;
    new_layer.name = unused_name(true);
    new_layer.mouse_inherit = true;
    profile->layers.push_back(std::move(new_layer));
    *created =
        with(path, 'l', static_cast<int>(profile->layers.size()) - 1);
  } else if (what == "bind" && path.layer >= 0 && path.binding < 0) {
    size_t total = 0;
    for (const kb::LayerDef &lay : profile->layers)
      total += lay.bindings.size();
    if (total >= static_cast<size_t>(kb::kMaxBindings))
      return false;
    layer(path).bindings.emplace_back();
    *created =
        with(path, 'b', static_cast<int>(layer(path).bindings.size()) - 1);
  } else if (what == "macro" && path.layer < 0 && path.macro < 0) {
    if (profile->macros.size() >= static_cast<size_t>(kb::kMaxMacros))
      return false;
    kb::MacroDef new_macro;
    new_macro.name = unused_name(false);
    new_macro.steps.push_back(new_step());
    profile->macros.push_back(std::move(new_macro));
    *created =
        with(path, 'm', static_cast<int>(profile->macros.size()) - 1);
  } else if (what == "step" && path.macro >= 0 && path.step < 0) {
    size_t total = 0;
    for (const kb::MacroDef &macro_def : profile->macros)
      total += macro_def.steps.size();
    if (total >= static_cast<size_t>(kb::kMaxMacroSteps))
      return false;
    macro(path).steps.push_back(new_step());
    *created =
        with(path, 's', static_cast<int>(macro(path).steps.size()) - 1);
  } else {
    return false;
  }
  return save(path);
}

int delete_item(const Path &path) {
  kb::Profile *profile = editable(path);
  if (!profile)
    return 0;
  int pages = 1;
  if (path.step >= 0) {
    macro(path).steps.erase(macro(path).steps.begin() + path.step);
  } else if (path.macro >= 0) {
    rename_references(false, macro(path).name, std::string());
    profile->macros.erase(profile->macros.begin() + path.macro);
    pages = 2;
  } else if (path.output >= 0) {
    binding(path).outputs.erase(binding(path).outputs.begin() + path.output);
  } else if (path.binding >= 0) {
    layer(path).bindings.erase(layer(path).bindings.begin() + path.binding);
  } else if (path.layer > 0) {
    rename_references(true, layer(path).name, std::string());
    profile->layers.erase(profile->layers.begin() + path.layer);
    pages = 2;
  } else {
    return 0;
  }
  s_deleted = path;
  s_deleted.word.clear();
  return save(path) ? pages : 0;
}

bool clear_modifiers(const Path &path) {
  if (!editable(path) || path.binding < 0 || path.output >= 0)
    return false;
  for (kb::Input &mod : binding(path).modifiers)
    mod = kb::kInputNone;
  return save(path);
}

SetInput set_input(const Path &path, kb::Input input,
                   const kb::Input *modifiers) {
  kb::Settings settings = kb::LoadSettings(kRoot);
  if (path.title == "all") {
    if (input == kb::kInputNone || !kb::IsValidSuspendKey(input))
      return SetInput::Reserved;
    settings.suspend_key = input;
    if (!kb::SaveSettings(kRoot, settings)) {
      notify("notify.kbm.save_failed");
      return SetInput::Failed;
    }
    request_reload();
    return SetInput::Ok;
  }
  if (!editable(path) || path.binding < 0 || path.output >= 0)
    return SetInput::Gone;
  if (input == settings.suspend_key)
    return SetInput::Reserved;
  kb::BindingDef &bind = binding(path);
  bind.input = input;
  for (int i = 0; i < kb::kMaxModifiers; ++i)
    bind.modifiers[i] =
        modifiers && modifiers[i] != input ? modifiers[i] : kb::kInputNone;
  return save(path) ? SetInput::Ok : SetInput::Failed;
}

bool get_value(const Path &path, std::string &out) {
  const std::string &name = path.word;
  if (path.title == "all") {
    if (name != "on")
      return false;
    out = kb::LoadSettings(kRoot).enabled ? "1" : "0";
    return true;
  }
  if (!editable(path))
    return false;
  if (visit_number(path, [&](auto &value) {
        out = std::to_string(static_cast<long>(value));
      }))
    return true;
  if (const PadName *pad = pad_field(name)) {
    const uint32_t mask = path.step >= 0   ? step(path).buttons
                          : path.output >= 0 ? output(path).buttons
                                              : 0;
    out = (mask & pad->mask) ? "1" : "0";
    return path.step >= 0 || path.output >= 0;
  }
  if (path.step >= 0) {
    const kb::MacroStep &macro_step = step(path);
    for (int axis = 0; axis < 4; ++axis)
      if (name == kStepAxes[axis]) {
        if (macro_step.axes[axis] == INT16_MIN)
          out = "u";
        else
          out = std::to_string((macro_step.axes[axis] < 0 ? -1 : 1) *
                               pct(macro_step.axes[axis], 32767));
        return true;
      }
    if (name == "tl2" || name == "tr2") {
      out = std::to_string(
          pct(name == "tl2" ? macro_step.l2 : macro_step.r2, 255));
      return true;
    }
    return false;
  }
  if (path.output >= 0) {
    const kb::OutputDef &out_def = output(path);
    if (name == "dir")
      out = std::to_string(direction_of(out_def));
    else if (name == "str" || name == "scale")
      out = std::to_string(pct(out_def.value, 32767));
    else if (name == "layer")
      out = std::to_string(std::max(find_layer_index(out_def.layer), 1));
    else if (name == "how")
      out = out_def.kind == kb::OutputKind::LayerToggle ? "1" : "0";
    else if (name == "macro")
      out = std::to_string(std::max(find_macro_index(out_def.macro), 0));
    else
      return false;
    return true;
  }
  if (path.macro >= 0 && name == "name") {
    out = macro(path).name;
    return true;
  }
  if (path.layer >= 0) {
    const uint8_t invert = layer(path).mouse.invert;
    if (name == "ix")
      out = (invert & 1) ? "1" : "0";
    else if (name == "iy")
      out = (invert & 2) ? "1" : "0";
    else if (name == "name")
      out = layer(path).name;
    else
      return false;
    return true;
  }
  return false;
}

bool set_value(const Path &path, const std::string &raw) {
  const std::string &name = path.word;
  const std::string value =
      raw == "true" ? "1" : raw == "false" ? "0" : raw;
  if (path.title == "all") {
    if (name != "on")
      return false;
    kb::Settings settings = kb::LoadSettings(kRoot);
    settings.enabled = value == "1";
    if (!kb::SaveSettings(kRoot, settings)) {
      notify("notify.kbm.save_failed");
      return false;
    }
    request_reload();
    return true;
  }
  if (!editable(path))
    return false;

  long parsed = 0;
  const bool numeric = parse_long(value, -100000, 100000, &parsed);
  if (numeric && visit_number(path, [&](auto &field) {
        using T = std::remove_reference_t<decltype(field)>;
        if constexpr (std::is_enum_v<T>) {
          field = static_cast<T>(std::clamp(parsed, 0L, 255L));
        } else if constexpr (std::is_same_v<T, bool>) {
          field = parsed != 0;
        } else {
          field = static_cast<T>(std::clamp<long>(
              parsed, std::numeric_limits<T>::min(),
              std::numeric_limits<T>::max()));
        }
      }))
    return true;

  if (const PadName *pad = pad_field(name)) {
    if (path.step < 0 && path.output < 0)
      return false;
    uint32_t &mask =
        path.step >= 0 ? step(path).buttons : output(path).buttons;
    mask = value == "1" ? (mask | pad->mask) : (mask & ~pad->mask);
    return true;
  }
  if (path.step >= 0) {
    kb::MacroStep &macro_step = step(path);
    for (int axis = 0; axis < 4; ++axis)
      if (name == kStepAxes[axis]) {
        if (value == "u")
          macro_step.axes[axis] = INT16_MIN;
        else if (numeric && parsed >= -100 && parsed <= 100)
          macro_step.axes[axis] =
              static_cast<int16_t>(parsed * 32767 / 100);
        else
          return false;
        return true;
      }
    if ((name == "tl2" || name == "tr2") && numeric && parsed >= 0 &&
        parsed <= 100) {
      (name == "tl2" ? macro_step.l2 : macro_step.r2) =
          static_cast<uint8_t>(parsed * 255 / 100);
      return true;
    }
    return false;
  }
  if (path.output >= 0) {
    kb::OutputDef &out = output(path);
    if (name == "dir" && numeric && parsed >= 0 && parsed < 8) {
      const int percent = std::max(pct(out.value, 32767), 1);
      out.axis = kDirections[parsed].axis;
      out.value = static_cast<int16_t>(
          (kDirections[parsed].positive ? 1 : -1) * percent * 32767 / 100);
      return true;
    }
    if ((name == "str" || name == "scale") && numeric && parsed >= 1 &&
        parsed <= 100) {
      out.value = static_cast<int16_t>(
          (out.value < 0 ? -1 : 1) * parsed * 32767 / 100);
      return true;
    }
    if (name == "layer" && numeric && parsed >= 1 &&
        parsed < static_cast<long>(s_edit.profile.layers.size())) {
      out.layer = s_edit.profile.layers[parsed].name;
      return true;
    }
    if (name == "how" && numeric && is_layer_output(out)) {
      out.kind = parsed ? kb::OutputKind::LayerToggle
                        : kb::OutputKind::LayerHold;
      return true;
    }
    if (name == "macro" && numeric && parsed >= 0 &&
        parsed < static_cast<long>(s_edit.profile.macros.size())) {
      out.macro = s_edit.profile.macros[parsed].name;
      return true;
    }
    return false;
  }
  if (name == "name" && (path.macro >= 0 || path.layer > 0)) {
    std::string cleaned;
    const bool is_layer = path.macro < 0;
    std::string &current =
        is_layer ? layer(path).name : macro(path).name;
    if (!clean_name(raw, &cleaned) ||
        (is_layer && cleaned.size() > kb::kMaxLayerNameBytes)) {
      notify("notify.kbm.bad_name");
      return false;
    }
    if (cleaned != current &&
        (is_layer ? find_layer_index(cleaned) : find_macro_index(cleaned)) >=
            0) {
      notify("notify.kbm.name_taken", cleaned.c_str());
      return false;
    }
    rename_references(is_layer, current, cleaned);
    current = cleaned;
    return true;
  }
  if (path.layer >= 0 && (name == "ix" || name == "iy")) {
    uint8_t &invert = layer(path).mouse.invert;
    const uint8_t bit = name == "ix" ? 1 : 2;
    invert = value == "1" ? static_cast<uint8_t>(invert | bit)
                          : static_cast<uint8_t>(invert & ~bit);
    return true;
  }
  return false;
}

}
