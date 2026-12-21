/* Copyright (C) 2026 AniketosHEN */
#include "onpress.hpp"
#include "aniketos_ui/monotonic_clock.hpp"
#include "aniketos_shell/system_ui/popup_menu.hpp"
#include "hooked_funcs.hpp"
#include "payload_center.hpp"
#include "settings_page_refresh.hpp"
#include "shellui_payloads.hpp"
#include "shellui_state.hpp"
#include "toolbox_navigation.hpp"

#include <aniketos/payload_config.h>

#include <algorithm>
#include <charconv>
#include <cstddef>
#include <string>
#include <string_view>
#include <system_error>
#include <unistd.h>
#include <utility>
#include <vector>

namespace {

bool enabled_value(const std::string &value) {
  return value == "1" || value == "true";
}

bool has_autostart_marker(const PayloadEntry &entry) {
  return access((entry.shellui_path + ".auto_start").c_str(), F_OK) == 0;
}

const aniketos::shellui::payload_center::Entry *active_entry() {
  return aniketos::shellui::payload_center::find_entry(g_ui.active_pldc_item);
}

PayloadEntry *entry_by_identity(const std::string &identity) {
  for (auto &entry : g_ui.payloads_list)
    if (entry.id == identity)
      return &entry;
  return nullptr;
}

void save_order(const std::vector<PayloadEntry *> &ordered) {
  for (std::size_t i = 0; i < ordered.size(); ++i) {
    AniketosPayloadConfig config{};
    aniketos_payload_config_load(ordered[i]->shellui_path.c_str(), &config);
    config.priority =
        std::max(0, ANIKETOS_PAYLOAD_PRIORITY_MAX - static_cast<int>(i) * 10);
    if (!aniketos_payload_config_save(ordered[i]->shellui_path.c_str(),
                                      &config))
      notify("notify.payload.config_save_failed", ordered[i]->name.c_str());
    ordered[i]->config = config;
  }
}

void swap_priorities(PayloadEntry &first, PayloadEntry &second) {
  AniketosPayloadConfig first_config{};
  AniketosPayloadConfig second_config{};
  aniketos_payload_config_load(first.shellui_path.c_str(), &first_config);
  aniketos_payload_config_load(second.shellui_path.c_str(), &second_config);
  std::swap(first_config.priority, second_config.priority);
  if (!aniketos_payload_config_save(first.shellui_path.c_str(), &first_config))
    notify("notify.payload.config_save_failed", first.name.c_str());
  if (!aniketos_payload_config_save(second.shellui_path.c_str(),
                                    &second_config))
    notify("notify.payload.config_save_failed", second.name.c_str());
  first.config = first_config;
  second.config = second_config;
}

OnPressResult master_toggle(OnPressContext &ctx) {
  const bool on = enabled_value(ctx.value);
  if (on == g_settings.payload_autostart_enabled)
    return OnPressResult::EarlyReturn;
  g_settings.payload_autostart_enabled = on;
  ctx.reload_main = true;
  notify("notify.payload_center.master_saved");
  return OnPressResult::Handled;
}

OnPressResult install_entry(OnPressContext &ctx) {
  ctx.dirty = false;
  const auto *entry = active_entry();
  if (!entry || entry->item.insecure || entry->item.unsupported_binary) {
    notify("notify.payload_center.not_installable");
    return OnPressResult::Consumed;
  }
  (void)aniketos::shellui::payload_center::start_install(*entry, true);
  return OnPressResult::Consumed;
}

OnPressResult remove_entry(OnPressContext &ctx) {
  ctx.dirty = false;
  const auto *entry = active_entry();
  if (!entry || entry->identity.empty() ||
      !aniketos::shellui::payload_center::remove_installed(
          entry->identity, entry->item.name)) {
    notify("notify.payload_center.remove_failed");
    return OnPressResult::Consumed;
  }
  aniketos::shellui::settings::refresh(ctx.instance);
  return OnPressResult::Consumed;
}

OnPressResult refresh_catalog(OnPressContext &ctx) {
  ctx.dirty = false;
  (void)aniketos::shellui::payload_center::start_refresh();
  return OnPressResult::Consumed;
}

OnPressResult refresh_installed(OnPressContext &ctx) {
  ctx.dirty = false;
  (void)aniketos::shellui::payload_center::refresh_installed_page();
  return OnPressResult::Consumed;
}

OnPressResult clear_payload_cache(OnPressContext &ctx) {
  ctx.dirty = false;
  aniketos::shellui::payload_center::clear_cache();
  notify("notify.payload_center.cache_cleared");
  return OnPressResult::Consumed;
}

OnPressResult add_source(OnPressContext &ctx) {
  ctx.dirty = false;
  aniketos::shellui::payload_center::request_add_source();
  return OnPressResult::Consumed;
}

OnPressResult search_catalog(OnPressContext &ctx) {
  ctx.dirty = false;
  aniketos::shellui::payload_center::request_search();
  return OnPressResult::Consumed;
}

OnPressResult clear_filter(OnPressContext &ctx) {
  ctx.dirty = false;
  g_ui.pldc_query.clear();
  (void)toolbox_push_resource("pldc_browse.xml");
  return OnPressResult::Consumed;
}

OnPressResult pick_entry(OnPressContext &ctx) {
  ctx.dirty = false;
  constexpr std::string_view kPrefix = "id_pldc_pick_";
  const std::string suffix = ctx.id.substr(kPrefix.size());
  std::size_t index = 0;
  const auto parsed = std::from_chars(
      suffix.data(), suffix.data() + suffix.size(), index);
  if (parsed.ec != std::errc{} ||
      parsed.ptr != suffix.data() + suffix.size() ||
      !aniketos::shellui::payload_center::select_visible_index(index))
    return OnPressResult::Consumed;
  return OnPressResult::Handled;
}

OnPressResult remove_source_entry(OnPressContext &ctx) {
  ctx.dirty = false;
  constexpr std::string_view kPrefix = "id_pldc_remove_source_";
  const std::string source_id = ctx.id.substr(kPrefix.size());
  if (aniketos::shellui::payload_center::remove_source(source_id))
    notify("notify.payload_center.source_removed");
  else
    notify("notify.payload_center.save_failed");
  return OnPressResult::Consumed;
}

OnPressResult add_autostart_pick(OnPressContext &ctx) {
  ctx.dirty = false;
  constexpr std::string_view kPrefix = "id_pldc_add_pick_";
  const std::string identity = ctx.id.substr(kPrefix.size());
  if (g_ui.payloads_list.empty())
    g_ui.payloads_list = shellui_scan_payloads();
  PayloadEntry *entry = entry_by_identity(identity);
  if (!entry || !shellui_payload_set_autostart(*entry, true))
    return OnPressResult::Consumed;
  notify("notify.payload_center.autostart_added", entry->name.c_str());
  (void)toolbox_pop_page();
  return OnPressResult::Consumed;
}

OnPressResult reorder_autostart_pick(OnPressContext &ctx) {
  ctx.dirty = false;
  constexpr std::string_view kPrefix = "id_pldc_move_";
  if (!g_ui.pldc_held.empty() ||
      !aniketos::shellui::payload_center::autostart_pick_allowed())
    return OnPressResult::Consumed;
  g_ui.pldc_held = ctx.id.substr(kPrefix.size());
  aniketos::shellui::payload_center::request_page_refresh(ctx.instance,
                                                          ctx.id);
  return OnPressResult::Consumed;
}

OnPressResult post_autostart(OnPressContext &ctx) {
  ctx.dirty = false;
  const std::string identity =
      aniketos::shellui::payload_center::post_install_identity();
  if (identity.empty())
    return OnPressResult::Consumed;
  PayloadEntry *entry = entry_by_identity(identity);
  if (!entry) {
    g_ui.payloads_list = shellui_scan_payloads();
    entry = entry_by_identity(identity);
  }
  if (entry && !shellui_payload_set_autostart(*entry,
                                              enabled_value(ctx.value)))
    aniketos::shellui::settings::refresh(ctx.instance);
  return OnPressResult::Consumed;
}

OnPressResult post_done(OnPressContext &ctx) {
  ctx.dirty = false;
  aniketos::shellui::payload_center::clear_post_install_page();
  (void)toolbox_pop_page();
  return OnPressResult::Consumed;
}

OnPressResult post_installed(OnPressContext &ctx) {
  ctx.dirty = false;
  aniketos::shellui::payload_center::clear_post_install_page();
  aniketos::shellui::payload_center::request_navigate_installed();
  (void)toolbox_pop_page();
  return OnPressResult::Consumed;
}

const OnPressExactEntry kExact[] = {
    {"id_pldc_master", master_toggle},
    {"id_pldc_install", install_entry},
    {"id_pldc_remove", remove_entry},
    {"id_pldc_refresh", refresh_catalog},
    {"id_pldc_refresh_list", refresh_installed},
    {"id_pldc_clear_cache", clear_payload_cache},
    {"id_pldc_add_source", add_source},
    {"id_pldc_search", search_catalog},
    {"id_pldc_clear_filter", clear_filter},
    {"id_pldc_post_autostart", post_autostart},
    {"id_pldc_post_done", post_done},
    {"id_pldc_post_installed", post_installed},
};

const OnPressPrefixEntry kPrefix[] = {
    {"id_pldc_add_pick_", add_autostart_pick},
    {"id_pldc_move_", reorder_autostart_pick},
    {"id_pldc_pick_", pick_entry},
    {"id_pldc_remove_source_", remove_source_entry},
};

}

const OnPressExactEntry *onpress_payload_center_exact(size_t *count) {
  *count = sizeof(kExact) / sizeof(kExact[0]);
  return kExact;
}

namespace aniketos::shellui::payload_center {

static uint32_t s_taken_buttons = 0;
static uint64_t s_dropped_ms = 0;
constexpr uint64_t kPickAfterDropMs = 400;

static void consume_buttons(GamePadData &data, uint32_t buttons) {
  data.Buttons = GamePadButtons(data.Buttons & ~buttons);
  data.ButtonsPrev = GamePadButtons(data.ButtonsPrev & ~buttons);
  data.ButtonsDown = GamePadButtons(data.ButtonsDown & ~buttons);
  data.ButtonsUp = GamePadButtons(data.ButtonsUp & ~buttons);
}

bool autostart_pick_allowed() {
  return AniketosUI::MonotonicMs() - s_dropped_ms >= kPickAfterDropMs;
}

bool filter_autostart_pad(GamePadData &data) {
  bool changed = false;
  if (s_taken_buttons) {
    const uint32_t still =
        static_cast<uint32_t>(data.Buttons) & s_taken_buttons;
    consume_buttons(data, s_taken_buttons);
    s_taken_buttons = still;
    changed = true;
  }
  if (!autostart_in_front()) {
    g_ui.pldc_held.clear();
    return changed;
  }
  const uint32_t down = data.ButtonsDown;
  if (g_ui.pldc_held.empty()) {
    if (!(down & Triangle) || SystemDialogs::PopupMenuOpen())
      return changed;
    s_taken_buttons |= Triangle;
    consume_buttons(data, Triangle);
    request_autostart_options({});
    return true;
  }

  constexpr uint32_t kMoving = Left | Up | Right | Down | Cross | Circle |
                               Triangle | Enter | Back | TouchPad;
  data.AnalogLeftX = data.AnalogLeftY = 0.0f;
  data.AnalogRightX = data.AnalogRightY = 0.0f;
  const std::string held = g_ui.pldc_held;
  if (down & (Up | Down)) {
    g_ui.payloads_list = shellui_scan_payloads();
    std::vector<PayloadEntry *> ordered;
    for (auto &entry : g_ui.payloads_list)
      if (has_autostart_marker(entry))
        ordered.push_back(&entry);
    const auto at = std::find_if(
        ordered.begin(), ordered.end(),
        [&](const PayloadEntry *entry) { return entry->id == held; });
    if (at == ordered.end()) {
      g_ui.pldc_held.clear();
    } else {
      auto target = at;
      if (down & Up) {
        if (target != ordered.begin())
          --target;
      } else if (target + 1 != ordered.end()) {
        ++target;
      }
      if (target != at) {
        if ((*at)->config.priority != (*target)->config.priority) {
          swap_priorities(**at, **target);
        } else {
          std::iter_swap(at, target);
          save_order(ordered);
        }
      }
    }
  } else if (down & (Cross | Circle | Triangle | Enter | Back)) {
    g_ui.pldc_held.clear();
    s_dropped_ms = AniketosUI::MonotonicMs();
    if (down & Triangle)
      request_autostart_options(held);
  }
  if (down & kMoving)
    request_autostart_refresh("id_pldc_move_" + held);
  s_taken_buttons |= down & kMoving;
  consume_buttons(data, kMoving);
  return true;
}

}

const OnPressPrefixEntry *onpress_payload_center_prefix(size_t *count) {
  *count = sizeof(kPrefix) / sizeof(kPrefix[0]);
  return kPrefix;
}
