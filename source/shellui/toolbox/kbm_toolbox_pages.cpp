/* Copyright (C) 2026 AniketosHEN */
#include "kbm_toolbox_internal.hpp"

#include "ps5_settings_ui.hpp"
#include "settings_page_refresh.hpp"
#include "toolbox_route.hpp"

#include <aniketos/distribution.h>

#include <algorithm>
#include <cstdlib>
#include <optional>
#include <utility>
#include <vector>

namespace kbm_toolbox {
namespace {

constexpr const char *kIconGame =
    ANIKETOS_DIST_USER_DATA_ROOT "/assets/icon_xml_game.png";

using Choices = std::vector<std::pair<std::string, std::string>>;

ps5ui::Page new_page(const Path &path, const char *page, std::string title) {
  return ps5ui::Page(
      "id_kbmpage-" + path_text(path) + (page ? std::string("-") + page : ""),
      std::move(title));
}

std::optional<std::string> opt_tr(const char *key) {
  return key ? std::optional<std::string>(tr(key)) : std::nullopt;
}

using Formatter = std::string (*)(long);

void num_list(ps5ui::Page &page, const Path &base, const char *field_name,
              const char *title_key, const char *sub_key,
              std::vector<long> values, Formatter formatter) {
  const Path path = field(base, field_name);
  std::string current;
  get_value(path, current);
  const long current_value = std::atol(current.c_str());
  if (!current.empty() &&
      std::find(values.begin(), values.end(), current_value) == values.end()) {
    values.push_back(current_value);
    std::sort(values.begin(), values.end());
  }
  const std::string element = element_id(path, field_name);
  page.list(element, tr(title_key),
            [&](ps5ui::ListBuilder &builder) {
              for (long value : values)
                builder.item(element + "." + std::to_string(value),
                             formatter(value), std::to_string(value));
            },
            opt_tr(sub_key), current);
}

void choice_list(ps5ui::Page &page, const Path &base, const char *field_name,
                 const char *title_key, const char *sub_key,
                 const Choices &items) {
  const Path path = field(base, field_name);
  std::string current;
  get_value(path, current);
  const std::string element = element_id(path, field_name);
  page.list(element, tr(title_key),
            [&](ps5ui::ListBuilder &builder) {
              for (const auto &[value, title] : items)
                builder.item(element + "." + value, title, value);
            },
            opt_tr(sub_key), current);
}

template <size_t N> Choices enum_items(const char *const (&keys)[N]) {
  Choices items;
  items.reserve(N);
  for (size_t i = 0; i < N; ++i)
    items.emplace_back(std::to_string(i), tr(keys[i]));
  return items;
}

void toggle(ps5ui::Page &page, const Path &base, const char *field_name,
            std::string title, const char *sub_key = nullptr) {
  const Path path = field(base, field_name);
  std::string value;
  get_value(path, value);
  page.toggle(element_id(path, field_name), std::move(title), value == "1",
              opt_tr(sub_key));
}

void action(ps5ui::Page &page, const Path &path, const char *field_name,
            const char *title_key, const char *sub_key = nullptr,
            const char *confirm_key = nullptr) {
  page.button(element_id(path, field_name), tr(title_key), opt_tr(sub_key),
              std::nullopt, std::nullopt, ps5ui::Style::None, opt_tr(confirm_key),
              confirm_key ? opt_tr("kbm.confirm_phrase") : std::nullopt);
}

void nav(ps5ui::Page &page, const Path &path, const char *page_name,
         std::string title, std::optional<std::string> sub) {
  page.link("id_kbmnav-" + path_text(path) +
                (page_name ? std::string("-") + page_name : ""),
            std::move(title), resource(path, page_name), std::move(sub));
}

void text(ps5ui::Page &page, const std::string &id, const char *key) {
  page.label(id, tr(key), ps5ui::Style::Left);
}

void heading(ps5ui::Page &page, const std::string &id, const char *key) {
  page.label(id, tr(key), ps5ui::Style::Center);
}

ps5ui::Node main_page() {
  const Path all{"all"};
  ps5ui::Page page = new_page(all, nullptr, tr("kbm.link"));
  const kb::Settings settings = kb::LoadSettings(kRoot);
  toggle(page, all, "on", tr("kbm.enabled"), "kbm.enabled.sub");
  page.button(element_id(all, "suspend"), tr("kbm.suspend"),
              format("kbm.suspend.sub_fmt", input_name(settings.suspend_key).c_str()),
              tr("kbm.suspend.desc"));
  page.link("id_kbmnav-help", tr("kbm.help"), "kbm-help.xml", tr("kbm.help.sub"));
  page.link("id_kbmnav-default", tr("kbm.default"), "kbm-default.xml",
            tr("kbm.default.sub"));
  heading(page, "id_kbm_games", "kbm.games");
  if (s_games.empty())
    text(page, "id_kbm_games_none", "kbm.games.none");

  const std::vector<std::string> own = kb::ListTitleProfiles(kRoot);
  for (const Game &game : s_games) {
    const char *summary_key = "kbm.game.default";
    if (std::find(own.begin(), own.end(), game.id) != own.end()) {
      kb::Profile profile;
      summary_key = kb::LoadProfile(kb::TitleProfilePath(kRoot, game.id), &profile) &&
                            !profile.enabled
                        ? "kbm.game.own_off"
                        : "kbm.game.own";
    }
    page.link("id_kbmnav-" + game.id, game.name, "kbm-" + game.id + ".xml",
              format(summary_key, game.id.c_str()), kIconGame);
  }
  return page.root();
}

ps5ui::Node help_page() {
  ps5ui::Page page = new_page(Path{"help"}, nullptr, tr("kbm.help"));
  for (const char *key :
       {"kbm.help.1", "kbm.help.2", "kbm.help.3", "kbm.help.4", "kbm.help.5",
        "kbm.help.6"})
    text(page, std::string("id_kbm_") + (key + 4), key);
  return page.root();
}

ps5ui::Node deleted_page(const Path &path, const char *page_name) {
  ps5ui::Page page = new_page(path, page_name, tr("kbm.link"));
  text(page, "id_kbm_deleted", "kbm.deleted");
  return page.root();
}

ps5ui::Node profile_page(const Path &path) {
  ps5ui::Page page = new_page(path, nullptr, game_name(path.title));
  if (!s_edit.own) {
    text(page, "id_kbm_uses_default", "kbm.profile.uses_default");
    action(page, path, "newtpl", "kbm.profile.create_template",
           "kbm.profile.create_template.sub");
    action(page, path, "newempty", "kbm.profile.create_empty",
           "kbm.profile.create_empty.sub");
    return page.root();
  }
  toggle(page, path, "on",
         tr(path.title == "default" ? "kbm.profile.enabled_default"
                                    : "kbm.profile.enabled"));
  toggle(page, path, "merge", tr("kbm.profile.merge"), "kbm.profile.merge.sub");

  heading(page, "id_kbm_layers", "kbm.layers");
  const kb::Profile &profile = s_edit.profile;
  for (size_t i = 0; i < profile.layers.size(); ++i)
    nav(page, with(path, 'l', static_cast<int>(i)), nullptr,
        layer_name(static_cast<int>(i)),
        format("kbm.layer.summary_fmt",
               static_cast<int>(profile.layers[i].bindings.size()),
               mouse_summary(profile.layers[i]).c_str()));
  if (profile.layers.size() < static_cast<size_t>(kb::kMaxLayers))
    action(page, path, "addlayer", "kbm.layer.add", "kbm.layer.add.sub");

  heading(page, "id_kbm_more", "kbm.more");
  nav(page, path, "macros", tr("kbm.macros"),
      format("kbm.macros.count_fmt", static_cast<int>(profile.macros.size())));
  action(page, path, "reset", "kbm.profile.reset", "kbm.profile.reset.sub",
         "kbm.profile.reset.confirm");
  action(page, path, "clear", "kbm.profile.clear", "kbm.profile.clear.sub",
         "kbm.profile.clear.confirm");
  if (path.title == "default")
    action(page, path, "delete", "kbm.profile.delete",
           "kbm.profile.delete_default.sub", "kbm.profile.delete_default.confirm");
  else
    action(page, path, "delete", "kbm.profile.delete",
           "kbm.profile.delete.sub", "kbm.profile.delete.confirm");
  return page.root();
}

ps5ui::Node layer_page(const Path &path) {
  const kb::LayerDef &layer_def = layer(path);
  ps5ui::Page page = new_page(path, nullptr, layer_name(path.layer));
  nav(page, path, "mouse", tr("kbm.mouse"), mouse_summary(layer_def));
  nav(page, path, "opts", tr("kbm.layer.options"),
      std::string(tr("kbm.socd")) + ": " +
          pick(kOpposingKeys, static_cast<long>(layer_def.opposing)));
  heading(page, "id_kbm_bindings", "kbm.bindings");
  if (layer_def.bindings.empty())
    text(page, "id_kbm_bindings_none", "kbm.bindings.none");
  for (size_t i = 0; i < layer_def.bindings.size(); ++i) {
    const kb::BindingDef &binding_def = layer_def.bindings[i];
    nav(page, with(path, 'b', static_cast<int>(i)), nullptr,
        binding_title(binding_def),
        gesture_summary(binding_def) + " · " + mode_summary(binding_def));
  }
  action(page, path, "addbind", "kbm.binding.add", "kbm.binding.add.sub");
  return page.root();
}

bool analog(const kb::OutputDef &output) {
  return output.kind == kb::OutputKind::AxisDirection ||
         output.kind == kb::OutputKind::Trigger;
}

ps5ui::Node binding_page(const Path &path) {
  const kb::BindingDef &binding_def = binding(path);
  ps5ui::Page page = new_page(path, nullptr, tr("kbm.binding.title"));
  page.button(element_id(path, "input"), tr("kbm.binding.input"),
              chord_name(binding_def), tr("kbm.binding.input.sub"));
  if (binding_def.modifiers[0] != kb::kInputNone ||
      binding_def.modifiers[1] != kb::kInputNone)
    action(page, path, "nomods", "kbm.binding.nomods");
  nav(page, path, "gesture", tr("kbm.binding.gesture"),
      gesture_summary(binding_def));
  nav(page, path, "mode", tr("kbm.binding.mode"), mode_summary(binding_def));

  heading(page, "id_kbm_outputs", "kbm.binding.outputs");
  if (binding_def.outputs.empty())
    text(page, "id_kbm_outputs_none", "kbm.binding.outputs.none");
  for (size_t i = 0; i < binding_def.outputs.size(); ++i) {
    const kb::OutputDef &output_def = binding_def.outputs[i];
    const bool ramp = analog(output_def) &&
                      (output_def.ramp.rise_ms || output_def.ramp.fall_ms);
    nav(page, with(path, 'o', static_cast<int>(i)), nullptr,
        output_summary(output_def),
        ramp ? format("kbm.sum.ramp_fmt",
                      static_cast<int>(output_def.ramp.rise_ms),
                      static_cast<int>(output_def.ramp.fall_ms))
             : std::string(tr(kind_key(output_def.kind))));
  }
  if (binding_def.outputs.size() <
      static_cast<size_t>(kb::kMaxOutputsPerBinding)) {
    heading(page, "id_kbm_add_output", "kbm.binding.add_output");
    for (const char *kind :
         {"button", "axis", "trigger", "layer", "macro", "scale", "suspend",
          "block"}) {
      const std::string kind_key_name = std::string("kbm.kind.") + kind;
      const std::string field_name = std::string("add") + kind;
      const std::string sub_key = kind_key_name + ".sub";
      action(page, path, field_name.c_str(), kind_key_name.c_str(),
             sub_key.c_str());
    }
  }
  action(page, path, "delbind", "kbm.binding.delete", nullptr,
         "kbm.binding.delete.confirm");
  return page.root();
}

ps5ui::Node macros_page(const Path &path) {
  ps5ui::Page page = new_page(path, "macros", tr("kbm.macros"));
  text(page, "id_kbm_macros_hint", "kbm.macros.hint");
  if (s_edit.profile.macros.empty())
    text(page, "id_kbm_macros_none", "kbm.macros.none");
  for (size_t i = 0; i < s_edit.profile.macros.size(); ++i)
    nav(page, with(path, 'm', static_cast<int>(i)), nullptr,
        s_edit.profile.macros[i].name,
        format("kbm.macro.steps_fmt",
               static_cast<int>(s_edit.profile.macros[i].steps.size())));
  if (s_edit.profile.macros.size() < static_cast<size_t>(kb::kMaxMacros))
    action(page, path, "addmacro", "kbm.macro.add");
  return page.root();
}

ps5ui::Node macro_page(const Path &path) {
  const kb::MacroDef &macro_def = macro(path);
  ps5ui::Page page = new_page(path, nullptr, macro_def.name);
  toggle(page, path, "repeat", tr("kbm.macro.repeat"), "kbm.macro.repeat.sub");
  nav(page, path, "opts", tr("kbm.macro.options"), macro_def.name);
  heading(page, "id_kbm_steps", "kbm.macro.steps");
  for (size_t i = 0; i < macro_def.steps.size(); ++i)
    nav(page, with(path, 's', static_cast<int>(i)), nullptr,
        std::to_string(i + 1) + ". " + step_summary(macro_def.steps[i]),
        fmt_ms(macro_def.steps[i].duration_ms));
  action(page, path, "addstep", "kbm.macro.add_step");
  return page.root();
}

ps5ui::Node layer_options_page(const Path &path) {
  ps5ui::Page page = new_page(path, "opts", tr("kbm.layer.options"));
  if (path.layer > 0)
    page.text_field(element_id(path, "name"), tr("kbm.layer.name"),
                    tr("kbm.layer.name.sub"), "basic_latin", "1", "23",
                    std::nullopt, std::nullopt, std::nullopt, layer(path).name);
  choice_list(page, path, "socd", "kbm.socd", "kbm.socd.sub",
              enum_items(kOpposingKeys));
  num_list(page, path, "move", "kbm.move_threshold", "kbm.move_threshold.sub",
           {500, 1000, 2000, 3000, 5000, 8000, 12000}, fmt_counts);
  if (path.layer > 0)
    action(page, path, "dellayer", "kbm.layer.delete", nullptr,
           "kbm.layer.delete.confirm");
  return page.root();
}

ps5ui::Node mouse_page(const Path &path) {
  ps5ui::Page page = new_page(path, "mouse", tr("kbm.mouse"));
  if (path.layer > 0)
    toggle(page, path, "inherit", tr("kbm.mouse.inherit"),
           "kbm.mouse.inherit.sub");
  choice_list(page, path, "mmode", "kbm.binding.mode", "kbm.mouse.mode.sub",
              enum_items(kMouseModeKeys));
  choice_list(page, path, "mstick", "kbm.mouse.stick", nullptr,
              {{"0", tr("kbm.stick.left")}, {"1", tr("kbm.stick.right")}});
  num_list(page, path, "sens", "kbm.mouse.sens", "kbm.mouse.sens.sub",
           {10, 20, 30, 40, 50, 60, 70, 80, 90, 100, 110, 120, 130, 140, 150,
            175, 200, 250, 300, 350, 400, 500, 700, 1000},
           fmt_x100);
  num_list(page, path, "yx", "kbm.mouse.yx", "kbm.mouse.yx.sub",
           {25, 50, 60, 70, 75, 80, 90, 100, 110, 120, 125, 130, 140, 150, 175,
            200, 250, 300},
           fmt_pct);
  num_list(page, path, "expo", "kbm.mouse.curve", "kbm.mouse.curve.sub",
           {50, 60, 70, 75, 80, 90, 100, 110, 120, 125, 130, 140, 150, 175, 200,
            250, 300},
           fmt_x100);
  num_list(page, path, "dz", "kbm.mouse.deadzone", "kbm.mouse.deadzone.sub",
           {0, 20, 40, 60, 80, 100, 120, 140, 160, 180, 200, 220, 240, 260, 280,
            300, 350, 400},
           fmt_permille);
  choice_list(page, path, "shape", "kbm.mouse.shape", "kbm.mouse.shape.sub",
              {{"0", tr("kbm.shape.circle")}, {"1", tr("kbm.shape.square")}});
  num_list(page, path, "outer", "kbm.mouse.outer", "kbm.mouse.outer.sub",
           {500, 600, 700, 800, 850, 900, 950, 1000}, fmt_permille);
  num_list(page, path, "smooth", "kbm.mouse.smoothing",
           "kbm.mouse.smoothing.sub",
           {4, 8, 12, 16, 20, 25, 30, 40, 50, 60, 80, 100}, fmt_ms);
  num_list(page, path, "boost", "kbm.mouse.boost", "kbm.mouse.boost.sub",
           {100, 110, 125, 150, 175, 200, 250, 300, 400}, fmt_x100);
  toggle(page, path, "ix", tr("kbm.mouse.invert_x"));
  toggle(page, path, "iy", tr("kbm.mouse.invert_y"));
  num_list(page, path, "range", "kbm.mouse.range", "kbm.mouse.range.sub",
           {50, 100, 200, 300, 400, 600, 800, 1000, 1500, 2000, 3000, 5000, 10000},
           fmt_counts);
  num_list(page, path, "spring", "kbm.mouse.spring", "kbm.mouse.spring.sub",
           {0, 5, 10, 20, 30, 50, 80, 120, 200, 400}, fmt_spring);
  return page.root();
}

void pulse_row(ps5ui::Page &page, const Path &path) {
  num_list(page, path, "pulse", "kbm.timing.pulse", "kbm.timing.pulse.sub",
           {16, 33, 50, 60, 80, 100, 150, 200, 300, 500}, fmt_ms);
}

ps5ui::Node gesture_page(const Path &path) {
  ps5ui::Page page = new_page(path, "gesture", tr("kbm.binding.gesture"));
  choice_list(page, path, "gesture", "kbm.binding.gesture",
              "kbm.binding.gesture.sub", enum_items(kGestureKeys));
  num_list(page, path, "tap", "kbm.timing.tap", "kbm.timing.tap.sub",
           {100, 150, 200, 250, 300, 400, 500}, fmt_ms);
  num_list(page, path, "long", "kbm.timing.long", "kbm.timing.long.sub",
           {200, 300, 400, 500, 600, 800, 1000, 1500, 2000}, fmt_ms);
  num_list(page, path, "double", "kbm.timing.double", "kbm.timing.double.sub",
           {150, 200, 250, 300, 400, 500}, fmt_ms);
  pulse_row(page, path);
  return page.root();
}

ps5ui::Node mode_page(const Path &path) {
  ps5ui::Page page = new_page(path, "mode", tr("kbm.binding.mode"));
  choice_list(page, path, "mode", "kbm.binding.mode", "kbm.binding.mode.sub",
              enum_items(kModeKeys));
  num_list(page, path, "hz", "kbm.turbo.rate", "kbm.turbo.rate.sub",
           {2, 4, 5, 6, 8, 10, 12, 15, 20, 25, 30}, fmt_hz);
  num_list(page, path, "duty", "kbm.turbo.duty", "kbm.turbo.duty.sub",
           {10, 20, 30, 40, 50, 60, 70, 80, 90}, fmt_pct);
  pulse_row(page, path);
  return page.root();
}

void ramp_rows(ps5ui::Page &page, const Path &path) {
  text(page, "id_kbm_ramp_hint", "kbm.ramp.hint");
  const std::vector<long> times = {0, 50, 100, 150, 200, 300, 400, 500, 750,
                                   1000, 1500, 2000, 3000};
  num_list(page, path, "rise", "kbm.ramp.rise", "kbm.ramp.rise.sub", times,
           fmt_ms);
  num_list(page, path, "fall", "kbm.ramp.fall", "kbm.ramp.fall.sub", times,
           fmt_ms);
  num_list(page, path, "rcurve", "kbm.ramp.curve", "kbm.ramp.curve.sub",
           {50, 70, 100, 150, 200, 250, 300}, fmt_x100);
}

ps5ui::Node output_page(const Path &path) {
  const kb::OutputDef &output_def = output(path);
  ps5ui::Page page = new_page(path, nullptr, tr(kind_key(output_def.kind)));
  const std::vector<long> strengths = {5, 10, 15, 20, 25, 30, 40, 50, 60, 70,
                                       75, 80, 90, 100};
  switch (output_def.kind) {
  case kb::OutputKind::Button:
    text(page, "id_kbm_buttons_hint", "kbm.out.buttons.hint");
    for (const PadName &pad : kPadNames)
      toggle(page, path, pad.field, pad_name(pad));
    break;
  case kb::OutputKind::AxisDirection: {
    Choices directions;
    for (size_t d = 0; d < sizeof(kDirections) / sizeof(kDirections[0]); ++d)
      directions.emplace_back(std::to_string(d), tr(kDirections[d].key));
    choice_list(page, path, "dir", "kbm.out.direction", nullptr, directions);
    num_list(page, path, "str", "kbm.out.strength", "kbm.out.strength.sub",
             strengths, fmt_pct);
    ramp_rows(page, path);
    break;
  }
  case kb::OutputKind::Trigger:
    choice_list(page, path, "trg", "kbm.out.trigger", nullptr,
                {{"0", "L2"}, {"1", "R2"}});
    num_list(page, path, "str", "kbm.out.strength", "kbm.out.strength.sub",
             strengths, fmt_pct);
    ramp_rows(page, path);
    break;
  case kb::OutputKind::LayerHold:
  case kb::OutputKind::LayerToggle: {
    if (s_edit.profile.layers.size() < 2) {
      text(page, "id_kbm_no_layers", "kbm.out.layer.none");
      break;
    }
    Choices names;
    for (size_t i = 1; i < s_edit.profile.layers.size(); ++i)
      names.emplace_back(std::to_string(i), s_edit.profile.layers[i].name);
    choice_list(page, path, "layer", "kbm.kind.layer", nullptr, names);
    choice_list(page, path, "how", "kbm.out.layer_how", nullptr,
                {{"0", tr("kbm.layer_how.hold")},
                 {"1", tr("kbm.layer_how.toggle")}});
    break;
  }
  case kb::OutputKind::Macro: {
    if (s_edit.profile.macros.empty()) {
      text(page, "id_kbm_no_macros", "kbm.out.macro.none");
      break;
    }
    Choices names;
    for (size_t i = 0; i < s_edit.profile.macros.size(); ++i)
      names.emplace_back(std::to_string(i), s_edit.profile.macros[i].name);
    choice_list(page, path, "macro", "kbm.kind.macro", nullptr, names);
    break;
  }
  case kb::OutputKind::StickScale:
    choice_list(page, path, "stick", "kbm.mouse.stick", nullptr,
                {{"0", tr("kbm.stick.left")}, {"1", tr("kbm.stick.right")}});
    num_list(page, path, "scale", "kbm.out.scale", "kbm.out.scale.sub",
             {10, 20, 25, 30, 40, 50, 60, 70, 75, 80, 90}, fmt_pct);
    break;
  case kb::OutputKind::MappingToggle:
    text(page, "id_kbm_kind_hint", "kbm.kind.suspend.sub");
    break;
  case kb::OutputKind::None:
    text(page, "id_kbm_kind_hint", "kbm.kind.block.sub");
    break;
  }
  action(page, path, "delout", "kbm.out.delete", nullptr,
         "kbm.out.delete.confirm");
  return page.root();
}

ps5ui::Node macro_options_page(const Path &path) {
  ps5ui::Page page = new_page(path, "opts", tr("kbm.macro.options"));
  page.text_field(element_id(path, "name"), tr("kbm.layer.name"),
                  tr("kbm.macro.name.sub"), "basic_latin", "1", "32",
                  std::nullopt, std::nullopt, std::nullopt, macro(path).name);
  action(page, path, "delmacro", "kbm.macro.delete", nullptr,
         "kbm.macro.delete.confirm");
  return page.root();
}

ps5ui::Node step_page(const Path &path) {
  ps5ui::Page page =
      new_page(path, nullptr, format("kbm.step.title_fmt", path.step + 1));
  num_list(page, path, "dur", "kbm.step.duration", "kbm.step.duration.sub",
           {16, 33, 50, 75, 100, 150, 200, 300, 500, 750, 1000, 1500, 2000,
            3000, 5000},
           fmt_ms);
  text(page, "id_kbm_step_hint", "kbm.step.hint");
  for (const PadName &pad : kPadNames)
    toggle(page, path, pad.field, pad_name(pad));
  const char *axis_fields[][3] = {
      {"lx", "kbm.step.lx", "h"},
      {"ly", "kbm.step.ly", "v"},
      {"rx", "kbm.step.rx", "h"},
      {"ry", "kbm.step.ry", "v"},
  };
  for (const auto &axis : axis_fields) {
    Choices items = {{"u", tr("kbm.step.untouched")}};
    const bool horizontal = axis[2][0] == 'h';
    for (int value = -100; value <= 100; value += 25) {
      if (value == 0)
        items.emplace_back("0", tr("kbm.centre"));
      else
        items.emplace_back(
            std::to_string(value),
            format(value < 0 ? (horizontal ? "kbm.dir.left_fmt"
                                           : "kbm.dir.up_fmt")
                             : (horizontal ? "kbm.dir.right_fmt"
                                           : "kbm.dir.down_fmt"),
                   std::abs(value)));
    }
    choice_list(page, path, axis[0], axis[1], nullptr, items);
  }
  for (const char *field_name : {"tl2", "tr2"}) {
    const Path field_path = field(path, field_name);
    std::string current;
    get_value(field_path, current);
    const std::string element = element_id(field_path, field_name);
    page.list(element, field_name[1] == 'l' ? "L2" : "R2",
              [&](ps5ui::ListBuilder &builder) {
                for (int value = 0; value <= 100; value += 25)
                  builder.item(element + "." + std::to_string(value),
                               fmt_pct(value), std::to_string(value));
              },
              tr("kbm.out.strength.sub"), current);
  }
  action(page, path, "delstep", "kbm.step.delete", nullptr,
         "kbm.step.delete.confirm");
  return page.root();
}

bool build(const Path &path, ps5ui::Node &out, bool *flat) {
  const std::string &word = path.word;
  *flat = true;
  if (path.title == "all") {
    out = main_page();
    return true;
  }
  if (path.title == "help") {
    out = help_page();
    return true;
  }
  load(path.title);
  if (path.layer < 0 && path.macro < 0 && word.empty()) {
    out = profile_page(path);
    return true;
  }
  if (!s_edit.own || under_deleted(path) || !in_range(path)) {
    out = deleted_page(path, word.empty() ? nullptr : word.c_str());
    return true;
  }
  if (path.layer >= 0) {
    *flat = false;
    if (path.output >= 0)
      out = output_page(path);
    else if (path.binding >= 0 && word == "gesture")
      out = gesture_page(path);
    else if (path.binding >= 0 && word == "mode")
      out = mode_page(path);
    else if (word == "mouse")
      out = mouse_page(path);
    else if (word == "opts")
      out = layer_options_page(path);
    else if (!word.empty())
      return false;
    else {
      *flat = true;
      out = path.binding >= 0 ? binding_page(path) : layer_page(path);
    }
    return true;
  }
  if (path.macro >= 0) {
    *flat = path.step < 0 && word.empty();
    if (path.step >= 0)
      out = step_page(path);
    else if (word == "opts")
      out = macro_options_page(path);
    else if (word.empty())
      out = macro_page(path);
    else
      return false;
    return true;
  }
  if (word == "macros") {
    out = macros_page(path);
    return true;
  }
  return false;
}

}

void generate_xml(std::string &xml, const std::string &resource_name) {
  std::string_view relative;
  if (!toolbox::settings_plugins_relative(resource_name, &relative))
    relative = resource_name;
  Path path;
  bool parsed = false;
  s_deleted = {};
  if (relative == "kbm.xml") {
    path.title = "all";
    parsed = true;
    s_edit.title.clear();
    scan_games();
  } else if (relative.starts_with("kbm-") && relative.ends_with(".xml")) {
    parsed = parse_tokens(relative.substr(4, relative.size() - 8), &path);
  }

  ps5ui::Node model;
  bool flat = false;
  if (!parsed || !build(path, model, &flat)) {
    model = deleted_page(Path{"help"}, "unknown");
    flat = false;
  }
  if (!flat) {
    xml = ps5ui::build_document(model);
    return;
  }
  xml = aniketos::shellui::settings::publish(model, [path](ps5ui::Node &next) {
    bool next_flat = false;
    return build(path, next, &next_flat) && next_flat;
  });
}

bool control_value(const std::string &id, std::string &out) {
  Path path;
  return parse_id(id, &path) && get_value(path, out);
}

}
