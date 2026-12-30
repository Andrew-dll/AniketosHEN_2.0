/* Copyright (C) 2025 OnionHEN / LightningMods */

#include <aniketos/distribution.h>

#include "account_activator.h"
#include "dynamic_ui_runtime.hpp"
#include "external_plugin_ui.hpp"
#include "external_sprx_ui.hpp"
#include "external_symbols.hpp"
#include "hooked_funcs.hpp"
#include "ipc.hpp"
#include "onion_cjson.hpp"
#include "aniketos_shell/hardware/firmware_version.hpp"
#include "aniketos_shell/system_ui/pin_lock.hpp"
#include "overlay_metrics.hpp"
#include "payload_center.hpp"
#include "plugins_registry.hpp"
#include "ps5_settings_ui.hpp"
#include "settings_page_refresh.hpp"
#include "shellui_payload_state.hpp"
#include "shellui_payloads.hpp"
#include "shellui_state.hpp"
#include "toolbox_helpers.hpp"
#include "toolbox_i18n.hpp"
#include "toolbox_route.hpp"
#include "toolbox_values.hpp"
#include "x5guard/diag.hpp"
#include "x5guard/dumper.hpp"
#include "x5guard/guard.hpp"

#include <aniketos/payload_config.h>
#include <aniketos/payload_identity.h>

#include <algorithm>
#include <cerrno>
#include <cstddef>
#include <cstdio>
#include <ctime>
#include <dirent.h>
#include <fcntl.h>
#include <optional>
#include <string>
#include <string_view>
#include <sys/stat.h>
#include <unistd.h>
#include <unordered_set>
#include <utility>
#include <vector>

namespace {

constexpr const char* kIconPlugins =
    ANIKETOS_DIST_USER_DATA_ROOT "/assets/icon_xml_plugins.png";
constexpr const char* kStatusSeparator = " \xC2\xB7 ";

std::string read_file_to_string(const char* path);

bool payload_enabled(const PayloadEntry& entry) {
  return if_exists((entry.shellui_path + ".auto_start").c_str());
}

const char* or_dash(const std::string& value) {
  return value.empty() ? "-" : value.c_str();
}

int payload_enabled_position(const std::vector<PayloadEntry>& list,
                             const PayloadEntry& target) {
  int position = 0;
  for (const auto& entry : list) {
    if (!payload_enabled(entry))
      continue;
    ++position;
    if (entry.id == target.id)
      return position;
  }
  return 0;
}

std::string payload_list_status(const PayloadEntry& entry, int position) {
  const bool running = shellui_payload_is_running(entry.tid.c_str());
  std::string text = toolbox_i18n::tr(payload_enabled(entry)
                                          ? "payload_center.enabled"
                                          : "payload_center.disabled");
  text += std::string(kStatusSeparator) +
          toolbox_i18n::tr(running ? "payload_center.running"
                                   : "payload_center.stopped");
  if (position > 0)
    text += std::string(kStatusSeparator) +
            toolbox_i18n::format("payload_center.position_fmt", position);
  return text;
}

struct PayloadMetaView {
  std::string name;
  std::string version;
  std::string source_name;
  std::string last_update;
  std::string category;
  std::string filename;
  std::string checksum;
  long long installed_at = 0;
  bool present = false;
};

PayloadMetaView payload_meta_view(const std::string& path) {
  PayloadMetaView view;
  const std::string raw = read_file_to_string((path + ".meta.json").c_str());
  if (raw.empty())
    return view;
  onion_cjson::Root root(raw);
  if (!root)
    return view;
  const char* id = onion_cjson::string_item(root.get(), "id", "");
  view.name = onion_cjson::string_item(root.get(), "name", "");
  view.version = onion_cjson::string_item(root.get(), "item_version", "");
  view.source_name = onion_cjson::string_item(root.get(), "source_name", "");
  view.last_update = onion_cjson::string_item(root.get(), "last_update", "");
  view.category = onion_cjson::string_item(root.get(), "category", "");
  view.filename = onion_cjson::string_item(root.get(), "filename", "");
  view.checksum = onion_cjson::string_item(root.get(), "checksum", "");
  const cJSON* installed =
      cJSON_GetObjectItemCaseSensitive(root.get(), "installed_at");
  if (cJSON_IsNumber(installed))
    view.installed_at = static_cast<long long>(installed->valuedouble);
  view.present = id[0] != '\0';
  return view;
}

std::string format_size(long long bytes) {
  char text[32] = {};
  if (bytes >= 1024 * 1024)
    std::snprintf(text, sizeof(text), "%.1f MB",
                  static_cast<double>(bytes) / (1024.0 * 1024.0));
  else if (bytes >= 1024)
    std::snprintf(text, sizeof(text), "%.1f KB",
                  static_cast<double>(bytes) / 1024.0);
  else
    std::snprintf(text, sizeof(text), "%lld B", bytes);
  return text;
}

std::string format_installed(long long epoch) {
  if (epoch <= 0)
    return "-";
  const time_t stamp = static_cast<time_t>(epoch);
  struct tm value {};
  if (!localtime_r(&stamp, &value))
    return "-";
  char text[32] = {};
  if (!std::strftime(text, sizeof(text), "%Y-%m-%d %H:%M", &value))
    return "-";
  return text;
}

void append_payload_entry(std::vector<PayloadEntry>& list,
                          const std::string& directory,
                          const char* filename) {
  if (!toolbox::is_payload_elf_name(filename))
    return;
  if (toolbox::display_path_for_ui(directory) == ANIKETOS_DIST_DATA_ROOT "/payloads" &&
      toolbox::is_legacy_payload_staging_name(filename))
    return;

  const std::string path = directory + "/" + filename;
  char identity[ANIKETOS_PAYLOAD_IDENTITY_SIZE] = {};
  if (!aniketos_payload_identity_from_path(path.c_str(), identity,
                                           sizeof(identity))) {
    return;
  }
  const int fd = open(path.c_str(), O_RDONLY);
  if (fd < 0)
    return;
  close(fd);

  char canonical[ANIKETOS_PAYLOAD_PATH_SIZE];
  if (!aniketos_payload_canonical_path(path.c_str(), canonical,
                                       sizeof(canonical)))
    return;

  PayloadEntry entry;
  entry.shellui_path = path;
  entry.tid = identity;
  entry.path = canonical;
  entry.name = filename;
  entry.version = "";
  entry.id = identity;
  const auto existing = std::find_if(
      list.begin(), list.end(),
      [&](const PayloadEntry& item) { return item.id == entry.id; });
  if (existing != list.end())
    return;

  aniketos_payload_config_load(path.c_str(), &entry.config);
  list.push_back(std::move(entry));
}

std::string read_file_to_string(const char* path) {
  struct stat st {};
  if (stat(path, &st) != 0 || st.st_size <= 0)
    return {};

  const int fd = open(path, O_RDONLY);
  if (fd < 0)
    return {};

  std::string data(static_cast<size_t>(st.st_size), '\0');
  size_t offset = 0;
  while (offset < data.size()) {
    const ssize_t count =
        read(fd, data.data() + offset, data.size() - offset);
    if (count < 0 && errno == EINTR)
      continue;
    if (count <= 0)
      break;
    offset += static_cast<size_t>(count);
  }
  close(fd);

  if (offset != data.size())
    return {};
  return data;
}

std::string join_authors(cJSON* root) {
  std::unordered_set<std::string> seen;
  std::string joined;
  cJSON* authors = onion_cjson::item(root, "authors");
  if (!cJSON_IsArray(authors))
    return joined;

  cJSON* author = nullptr;
  cJSON_ArrayForEach(author, authors) {
    const char* value = onion_cjson::string_value(author);
    if (!value || !seen.insert(value).second)
      continue;
    if (!joined.empty())
      joined += ", ";
    joined += value;
  }
  return joined;
}

template <typename G>
void append_cheat_array(G& page, cJSON* cheats,
                        const std::string& game_name, bool can_toggle,
                        const std::string& session_id) {
  if (!cJSON_IsArray(cheats))
    return;

  cJSON* entry = nullptr;
  cJSON_ArrayForEach(entry, cheats) {
    const std::string name = onion_cjson::string_item(entry, "name", "");
    const std::string raw_description =
        onion_cjson::string_item(entry, "description", "");
    const std::string description =
        raw_description.empty() ? toolbox_i18n::tr("cheats.on_off")
                                : raw_description;
    const bool enabled = onion_cjson::bool_item(entry, "enabled");
    const std::string key = onion_cjson::string_item(entry, "key", "");
    if (can_toggle) {
      const std::string id_attr = "id_cheat_" + session_id + "|" + key;
      g_ui.set_cheat_toggle(id_attr, enabled);
      page.toggle(id_attr, name, enabled, std::nullopt, description);
    } else {
      page.button("id_cheat_view_" + key, name,
                  toolbox_i18n::format("cheats.enable_fmt", game_name.c_str(),
                                       name.c_str()),
                  description);
    }
  }
}

template <typename G>
void append_cheat_entries(G& page, cJSON* root,
                          const std::string& game_name, bool can_toggle,
                          const std::string& session_id) {
  cJSON* groups = onion_cjson::item(root, "groups");
  if (!cJSON_IsArray(groups) || cJSON_GetArraySize(groups) == 0) {
    append_cheat_array(page, onion_cjson::item(root, "cheats"), game_name,
                       can_toggle, session_id);
    return;
  }

  int group_index = 0;
  cJSON* group = nullptr;
  cJSON_ArrayForEach(group, groups) {
    const std::string format = onion_cjson::string_item(group, "format", "");
    const std::string source_id =
        onion_cjson::string_item(group, "sourceId", "");
    const std::string authors = join_authors(group);
    std::string heading =
        format.empty() ? toolbox_i18n::tr("cheats.group.unnamed") : format;
    if (!source_id.empty())
      heading += " / " + source_id;
    if (!authors.empty())
      heading += " / " + authors;
    const int index = group_index++;
    if (index > 0)
      page.label("id_cheat_group_spacer_" + std::to_string(index), "　",
                 ps5ui::Style::Center);
    page.label("id_cheat_group_" + std::to_string(index), heading,
               ps5ui::Style::Center);
    append_cheat_array(page, onion_cjson::item(group, "cheats"), game_name,
                       can_toggle, session_id);
  }
}

}

void generate_account_xml(std::string& xml_buffer) {
  Activator activator(true);
  ps5ui::Page page("id_account_activation", toolbox_i18n::tr("account.title"));
  page.root_style(ps5ui::Style::Center);

  if (!activator.Valid()) {
    page.label("id_account_error", toolbox_i18n::tr("account.error.read"),
               ps5ui::Style::Center);
    xml_buffer = page.build();
    return;
  }

  const char* username = activator.currentUser.Username.empty()
                             ? "-"
                             : activator.currentUser.Username.c_str();
  page.label("id_account_user",
             toolbox_i18n::format("account.user_fmt", username),
             ps5ui::Style::Center);

  const std::string override_text = g_settings.account_override_id;
  page.text_field("id_account_override", toolbox_i18n::tr("account.override"),
                  toolbox_i18n::tr("account.override.sub"), "basic_latin", "0",
                  "18", std::nullopt, toolbox_i18n::tr("account.override.confirm"),
                  toolbox_i18n::tr("account.override.confirm_phrase"),
                  override_text);

  if (!activator.IsNotActivated()) {
    const std::string id_hex =
        FormatAccountID(activator.currentUser.accountID);
    page.label("id_account_status", toolbox_i18n::tr("account.status.activated"),
               ps5ui::Style::Center)
        .label("id_account_id", toolbox_i18n::format("account.id_fmt", id_hex.c_str()),
               ps5ui::Style::Center)
        .button("id_activate_account",
                toolbox_i18n::tr("account.replace"),
                toolbox_i18n::tr("account.replace.sub"), std::nullopt,
                std::nullopt, ps5ui::Style::Center,
                toolbox_i18n::tr("account.replace.confirm"),
                toolbox_i18n::tr("account.activate.confirm_phrase"));
  } else {
    page.label("id_account_status",
               toolbox_i18n::tr("account.status.not_activated"),
               ps5ui::Style::Center)
        .label("id_account_warning", toolbox_i18n::tr("account.warning"),
               ps5ui::Style::Center)
        .button("id_activate_account", toolbox_i18n::tr("account.activate"),
                toolbox_i18n::tr("account.activate.sub"), std::nullopt,
                std::nullopt, ps5ui::Style::Center,
                toolbox_i18n::tr("account.activate.confirm"),
                toolbox_i18n::tr("account.activate.confirm_phrase"));
  }

  xml_buffer = page.build();
}

std::vector<PayloadEntry> shellui_scan_payloads() {
  static const std::vector<std::string> kPayloadDirs = {
      ANIKETOS_DIST_USER_DATA_ROOT "/payloads",
      ANIKETOS_DIST_DATA_ROOT "/payloads",
      "/usb0/" ANIKETOS_DIST_DIR_NAME "/payloads",
      "/usb1/" ANIKETOS_DIST_DIR_NAME "/payloads",
      "/usb2/" ANIKETOS_DIST_DIR_NAME "/payloads",
      "/usb3/" ANIKETOS_DIST_DIR_NAME "/payloads",
      "/usb0/" ANIKETOS_DIST_LEGACY_DIR_NAME "/payloads",
      "/usb0/onionhen/payloads",
      "/usb1/" ANIKETOS_DIST_LEGACY_DIR_NAME "/payloads",
      "/usb1/onionhen/payloads",
      "/usb2/" ANIKETOS_DIST_LEGACY_DIR_NAME "/payloads",
      "/usb2/onionhen/payloads",
      "/usb3/" ANIKETOS_DIST_LEGACY_DIR_NAME "/payloads",
      "/usb3/onionhen/payloads",
  };

  std::vector<PayloadEntry> list;
  for (const auto& directory : kPayloadDirs) {
    DIR* dir = opendir(directory.c_str());
    if (!dir) {
      continue;
    }
    while (struct dirent* entry = readdir(dir))
      append_payload_entry(list, directory, entry->d_name);
    closedir(dir);
  }

  std::sort(list.begin(), list.end(),
            [](const PayloadEntry& a, const PayloadEntry& b) {
              return aniketos_payload_compare(a.config.priority, a.path.c_str(),
                                           b.config.priority, b.path.c_str()) < 0;
            });
  return list;
}

static bool payloads_model(ps5ui::Node& model) {
  g_ui.payloads_list = shellui_scan_payloads();
  ps5ui::Page page("id_payload", toolbox_i18n::tr("payload_center.manage"));

  for (const auto& entry : g_ui.payloads_list) {
    const int entry_position =
        payload_enabled_position(g_ui.payloads_list, entry);
    const PayloadMetaView meta = payload_meta_view(entry.shellui_path);
    const std::string display =
        meta.name.empty() ? entry.name : meta.name;
    page.link("id_payload_item_" + entry.id, display,
              toolbox::payload_config_xml(entry.id),
              payload_list_status(entry, entry_position), kIconPlugins);
  }
  if (g_ui.payloads_list.empty())
    page.label("id_payload_empty",
               toolbox_i18n::tr("payload_center.manage.empty"),
               ps5ui::Style::Center);
  model = page.root();
  return true;
}

void generate_payload_xml(std::string& xml_buffer) {
  ps5ui::Node model;
  payloads_model(model);
  xml_buffer = aniketos::shellui::settings::publish(model, payloads_model);
}

static bool payload_config_model(ps5ui::Node& model,
                                 const std::string& payload_id) {
  if (g_ui.payloads_list.empty())
    g_ui.payloads_list = shellui_scan_payloads();
  const auto found = std::find_if(
      g_ui.payloads_list.begin(), g_ui.payloads_list.end(),
      [&](const PayloadEntry& entry) { return entry.id == payload_id; });
  if (found == g_ui.payloads_list.end()) {
    ps5ui::Page page("id_payload_config", toolbox_i18n::tr("payload.title"));
    page.label("id_payload_missing", toolbox_i18n::tr("payload.missing"));
    model = page.root();
    return true;
  }
  const bool running = shellui_payload_is_running(found->tid.c_str());
  aniketos_payload_config_load(found->shellui_path.c_str(), &found->config);
  const PayloadMetaView meta = payload_meta_view(found->shellui_path);
  const int position = payload_enabled_position(g_ui.payloads_list, *found);
  ps5ui::Page page("id_payload_config", found->name);
  page.label("id_payload_path", found->path)
      .label("id_payload_status", payload_list_status(*found, position),
             ps5ui::Style::Center)
      .toggle("id_payload_run_" + found->id,
              toolbox_i18n::tr("payload.current_session"), running,
              toolbox_i18n::tr("payload.current_session.sub"));
  const bool removable =
      found->path.rfind(ANIKETOS_DIST_DATA_ROOT "/payloads/", 0) == 0;
  if (removable) {
    page.button("id_payload_remove_" + found->id,
                toolbox_i18n::tr("payload_center.remove"),
                toolbox_i18n::tr("payload_center.remove.sub"), std::nullopt,
                std::nullopt, ps5ui::Style::None,
                toolbox_i18n::format("payload_center.confirm.remove_fmt",
                                     found->name.c_str()),
                toolbox_i18n::confirm_phrase());
  }
  aniketos::shellui::payload_center::reload(true);
  const auto *catalog_entry =
      aniketos::shellui::payload_center::find_installed_identity(found->id);
  const bool update_available =
      catalog_entry && catalog_entry->update_available;
  struct stat payload_stat {};
  const long long payload_size =
      stat(found->shellui_path.c_str(), &payload_stat) == 0
          ? static_cast<long long>(payload_stat.st_size)
          : 0;
  if (meta.present) {
    page.label("id_payload_meta_version",
               toolbox_i18n::format("payload_center.meta.version_fmt",
                                    or_dash(meta.version)))
        .label("id_payload_meta_source",
               toolbox_i18n::format("payload_center.meta.source_fmt",
                                    or_dash(meta.source_name)))
        .label("id_payload_meta_updated",
               toolbox_i18n::format("payload_center.meta.updated_fmt",
                                    or_dash(meta.last_update)))
        .label("id_payload_meta_category",
               toolbox_i18n::format("payload_center.meta.category_fmt",
                                    or_dash(meta.category)))
        .label("id_payload_meta_filename",
               toolbox_i18n::format("payload_center.meta.filename_fmt",
                                    or_dash(meta.filename)))
        .label("id_payload_meta_installed",
               toolbox_i18n::format("payload_center.meta.installed_fmt",
                                    format_installed(meta.installed_at).c_str()));
  }
  page.label("id_payload_meta_size",
             toolbox_i18n::format("payload_center.meta.size_fmt",
                                  format_size(payload_size).c_str()));
  if (meta.present) {
    page.label("id_payload_meta_checksum",
               toolbox_i18n::format("payload_center.meta.checksum_fmt",
                                    or_dash(meta.checksum.substr(0, 16))));
    if (update_available) {
      page.button("id_payload_update_" + found->id,
                  toolbox_i18n::tr("payload_center.update"),
                  toolbox_i18n::tr("payload_center.update.sub"),
                  meta.source_name.empty()
                      ? std::nullopt
                      : std::optional<std::string>(meta.source_name),
                  std::nullopt, ps5ui::Style::None,
                  running ? std::optional<std::string>(toolbox_i18n::format(
                                "payload_center.confirm.install_fmt",
                                found->name.c_str()))
                          : std::nullopt,
                  running ? std::optional<std::string>(
                                toolbox_i18n::confirm_phrase())
                          : std::nullopt);
    }
  }
  model = page.root();
  return true;
}

void generate_payload_config_xml(std::string& xml_buffer,
                                 const std::string& payload_id) {
  ps5ui::Node model;
  payload_config_model(model, payload_id);
  xml_buffer = aniketos::shellui::settings::publish(
      model, [payload_id](ps5ui::Node& next) {
        return payload_config_model(next, payload_id);
      });
}

void generate_overlay_metric_xml(std::string& xml_buffer,
                                 const std::string& metric_id) {
  const auto *row = aniketos::overlay::metric_ui_by_name(metric_id);
  if (!row) {
    ps5ui::Page page("id_overlay_metric", toolbox_i18n::tr("overlay.group"));
    page.label("id_overlay_metric_missing",
               toolbox_i18n::tr("overlay.group.sub"));
    xml_buffer = page.build();
    return;
  }

  auto order = g_settings.overlay_order;
  aniketos::overlay_normalize_order(order);
  ps5ui::Page page("id_overlay_metric", toolbox_i18n::tr(row->title_key));
  page.toggle(row->enable_id, toolbox_i18n::tr(row->title_key),
              aniketos::overlay::metric_toggle_on(g_settings, row->metric),
              toolbox_i18n::tr(row->desc_key))
      .list(
          row->order_id, toolbox_i18n::tr("overlay.item.order"),
          [](ps5ui::ListBuilder& list) {
            for (int position = 1; position <= aniketos::kOverlayMetricCount;
                 ++position) {
              const std::string value = std::to_string(position);
              list.item("id_overlay_order_" + value, value, value);
            }
          },
          toolbox_i18n::tr("overlay.item.order.sub"),
          std::to_string(aniketos::overlay_metric_position(
              order, row->metric)));
  if (row->metric == aniketos::kOverlayMetricCpu) {
    page.toggle("id_all_cpu_usage", toolbox_i18n::tr("overlay.cpu_all"),
                g_settings.all_cpu_usage,
                toolbox_i18n::tr("overlay.cpu_all.desc"));
  }
  xml_buffer = page.build();
}

static bool overlay_metrics_model(ps5ui::Node &model) {
  constexpr const char *kIcon =
      ANIKETOS_DIST_USER_DATA_ROOT "/assets/icon_xml_overlay.png";
  ps5ui::Page page("id_overlay_metrics", toolbox_i18n::tr("overlay.items"));
  auto order = g_settings.overlay_order;
  aniketos::overlay_normalize_order(order);
  for (const int metric : order) {
    const auto *row = aniketos::overlay::metric_ui_by_metric(metric);
    const int position = aniketos::overlay_metric_position(order, metric);
    const bool on = aniketos::overlay::metric_toggle_on(g_settings, metric);
    page.link(std::string("id_overlay_item_") + row->name,
              toolbox_i18n::tr(row->title_key),
              toolbox::overlay_metric_xml(row->name),
              toolbox_i18n::format(on ? "overlay.item.status_on_fmt"
                                      : "overlay.item.status_off_fmt",
                                   position),
              kIcon);
  }
  model = page.root();
  return true;
}

void generate_overlay_metrics_xml(std::string &xml_buffer) {
  ps5ui::Node model;
  overlay_metrics_model(model);
  xml_buffer = aniketos::shellui::settings::publish(model, overlay_metrics_model);
}

static bool plugins_model(ps5ui::Node &model) {
  using namespace aniketos::plugins;

  ps5ui::Page page("id_plugins", toolbox_i18n::tr("plugins.title"));

  for (const auto &descriptor : kRegistry) {
    const char *status = descriptor.sub_key;
    if (std::string_view(descriptor.key) == "kstuff") {
      status = g_settings.kstuff_autoload ? "plugin.kstuff.status.autoload"
                                          : "plugin.kstuff.status.manual";
    }
    page.link(descriptor.toggle_id, toolbox_i18n::tr(descriptor.title_key),
              descriptor.config_xml, toolbox_i18n::tr(status));
  }

  const auto settings = aniketos::shellui::dynamic_ui::plugin_settings_links();
  const auto inventory = aniketos::shellui::external_plugins::append_inventory(
      page, settings);
  aniketos::shellui::dynamic_ui::append_plugin_links(page, settings,
                                                     inventory.matched_settings);

  model = page.root();
  return inventory.available;
}

static bool sprx_model(ps5ui::Node &model) {
  ps5ui::Page page("id_sprx", toolbox_i18n::tr("sprx.title"));
  const bool available = aniketos::shellui::external_sprx::append_inventory(page);
  model = page.root();
  return available;
}

void generate_plugins_xml(std::string &xml_buffer) {
  ps5ui::Node model;
  plugins_model(model);
  xml_buffer = aniketos::shellui::settings::publish(model, plugins_model);
}

void generate_sprx_xml(std::string &xml_buffer) {
  ps5ui::Node model;
  sprx_model(model);
  xml_buffer = aniketos::shellui::settings::publish(model, sprx_model);
}

static bool kstuff_model(ps5ui::Node &model) {
  using namespace aniketos::plugins;
  const Descriptor *descriptor = find_by_key("kstuff");
  const char *title_key = descriptor ? descriptor->title_key : "plugins.title";
  ps5ui::Page page("id_plugin_config", toolbox_i18n::tr(title_key));
  page.toggle("id_plugin_kstuff_autoload", toolbox_i18n::tr("kstuff.autoload"),
              g_settings.kstuff_autoload, toolbox_i18n::tr("kstuff.autoload.sub"))
      .button("id_plugin_delete_kstuff", toolbox_i18n::tr("kstuff.delete"),
              std::nullopt, toolbox_i18n::tr("kstuff.delete.desc"));
  model = page.root();
  return true;
}

void generate_kstuff_config_xml(std::string &xml_buffer) {
  ps5ui::Node model;
  kstuff_model(model);
  xml_buffer = aniketos::shellui::settings::publish(model, kstuff_model);
}

void generate_plugin_config_xml(std::string &xml_buffer) {
  if (g_ui.active_plugin == "kstuff") {
    generate_kstuff_config_xml(xml_buffer);
    return;
  }
  ps5ui::Page page("id_plugin_config", toolbox_i18n::tr("plugins.title"));
  page.label("id_plugin_missing",
             toolbox_i18n::tr("plugins.external.missing"));
  xml_buffer = page.build();
}

void generate_cheats_xml(std::string& new_xml, std::string& not_open_tid,
                         bool running_as_debug_settings, bool show_while_not_open) {
  const std::string list_id =
      running_as_debug_settings ? "id_debug_settings" : "id_cheat_title";

  int appid = -1;
  std::string running_tid;
  g_ui.is_game_open = Get_Running_App_TID(running_tid, appid);
  g_ui.is_current_game_open =
      g_ui.is_game_open &&
      (!show_while_not_open || running_tid == not_open_tid);

  if (!g_ui.is_game_open && !show_while_not_open) {
    ps5ui::Page page(list_id, toolbox_i18n::tr("cheats.none"));
    page.label("id_cheat_no_game", toolbox_i18n::tr("cheats.none.hint"),
               ps5ui::Style::Center);
    new_xml = page.build();
    return;
  }

  const std::string target_tid =
      show_while_not_open ? not_open_tid : running_tid;
  IPC_Client& client = IPC_Client::getInstance(true);

  std::string game_ver;
  const bool have_version = client.GameVerFromTid(target_tid, game_ver);
  const std::string display_ver =
      have_version ? game_ver : toolbox_i18n::tr("cheats.ver_unknown");

  ps5ui::Page page(list_id, toolbox_i18n::format("cheats.title_fmt",
                                      target_tid.c_str(),
                                      display_ver.c_str()));

  if (show_while_not_open && !g_ui.is_current_game_open) {
    page.label("id_cheat_disclaimer",
               toolbox_i18n::format("cheats.not_running_fmt", target_tid.c_str()),
               ps5ui::Style::Center);
  }

  std::string cheat_path;
  aniketos_bigapp_process_t process{};
  int process_result = -1;
  if (g_ui.is_current_game_open)
    process_result = aniketos_resolve_running_bigapp(&process);
  const bool have_process = process.pid > 0 &&
                            process.session_generation != 0 &&
                            process.process_name[0] != '\0';
  const bool runtime_request =
      g_ui.is_game_open && g_ui.is_current_game_open && have_process &&
      (process_result == 0 || process_result == -2);
  const std::string mode = runtime_request ? "runtime" : "browse";
  const int cheat_pid = runtime_request ? process.pid : 0;
  if (!client.GetGameCheats(target_tid, cheat_path, mode, cheat_pid,
                            runtime_request ? process.appid : 0,
                            runtime_request ? process.process_name : "",
                            runtime_request ? process.session_generation : 0,
                            true)) {
    page.label("id_cheat_missing", toolbox_i18n::tr("cheats.missing"),
               ps5ui::Style::Center);
    new_xml = page.build();
    return;
  }

  const std::string json_string = read_file_to_string(cheat_path.c_str());
  unlink(cheat_path.c_str());
  if (json_string.empty()) {
    new_xml = page.build();
    return;
  }

  onion_cjson::Root res_json(json_string);
  if (!res_json) {
    new_xml = page.build();
    return;
  }

  const std::string game_name =
      onion_cjson::string_item(res_json.get(), "name", "");
  page.label("id_cheat_title", "★ " + game_name + " ★", ps5ui::Style::Center);

  const std::string authors = join_authors(res_json.get());
  page.label("credits", toolbox_i18n::format("cheats.authors_fmt", authors.c_str()),
             ps5ui::Style::Center);

  append_cheat_entries(
      page, res_json.get(), game_name,
      onion_cjson::bool_item(res_json.get(), "canToggle"),
      onion_cjson::string_item(res_json.get(), "sessionId", ""));
  new_xml = page.build();
}

namespace {

constexpr const char* kIconPkg =
    ANIKETOS_DIST_USER_DATA_ROOT "/assets/icon_xml_package.png";
constexpr const char* kIconGame =
    ANIKETOS_DIST_USER_DATA_ROOT "/assets/icon_xml_game.png";
constexpr const char* kIconCheats =
    ANIKETOS_DIST_USER_DATA_ROOT "/assets/icon_xml_cheats.png";
constexpr const char* kIconDownload =
    ANIKETOS_DIST_USER_DATA_ROOT "/assets/icon_xml_download.png";
constexpr const char* kIconMonitor =
    ANIKETOS_DIST_USER_DATA_ROOT "/assets/icon_xml_monitor.png";
constexpr const char* kIconAccount =
    ANIKETOS_DIST_USER_DATA_ROOT "/assets/icon_xml_account.png";
constexpr const char* kIconNetwork =
    ANIKETOS_DIST_USER_DATA_ROOT "/assets/icon_xml_network.png";
constexpr const char* kIconSettings =
    ANIKETOS_DIST_USER_DATA_ROOT "/assets/icon_xml_settings.png";
constexpr const char* kIconShortcuts =
    ANIKETOS_DIST_USER_DATA_ROOT "/assets/icon_xml_shortcuts.png";
constexpr const char* kIconDebug =
    ANIKETOS_DIST_USER_DATA_ROOT "/assets/icon_xml_debug.png";
constexpr const char* kIconAbout =
    ANIKETOS_DIST_USER_DATA_ROOT "/assets/icon_xml_about.png";
constexpr const char* kIconOverlay =
    ANIKETOS_DIST_USER_DATA_ROOT "/assets/icon_xml_overlay.png";
constexpr const char* kIconTitleId =
    ANIKETOS_DIST_USER_DATA_ROOT "/assets/icon_xml_title_id.png";
constexpr const char* kIconMenuOption =
    ANIKETOS_DIST_USER_DATA_ROOT "/assets/icon_xml_menu_option.png";
constexpr const char* kIconFan =
    ANIKETOS_DIST_USER_DATA_ROOT "/assets/icon_xml_fan.png";
constexpr const char* kIconRestMode =
    ANIKETOS_DIST_USER_DATA_ROOT "/assets/icon_xml_restmode.png";
constexpr const char* kIconHardDrive =
    ANIKETOS_DIST_USER_DATA_ROOT "/assets/icon_xml_hardrive.png";
constexpr const char* kIconDiscLicense =
    ANIKETOS_DIST_USER_DATA_ROOT "/assets/icon_xml_disc_license.png";
constexpr const char* kIconThanks =
    ANIKETOS_DIST_USER_DATA_ROOT "/assets/icon_xml_thanks.png";
constexpr const char* kIconProject =
    ANIKETOS_DIST_USER_DATA_ROOT "/assets/icon_xml_project.png";
constexpr const char* kIconSocialX =
    ANIKETOS_DIST_USER_DATA_ROOT "/assets/icon_xml_social_x.png";
constexpr const char* kIconSocialDiscord =
    ANIKETOS_DIST_USER_DATA_ROOT "/assets/icon_xml_social_discord.png";
constexpr const char* kIconSocialTelegram =
    ANIKETOS_DIST_USER_DATA_ROOT "/assets/icon_xml_social_telegram.png";
constexpr const char* kIconUpdate =
    ANIKETOS_DIST_USER_DATA_ROOT "/assets/icon_xml_update.png";

bool toolbox_on(const char* id) {
  return resolve_toolbox_control_value(id) == "1";
}

std::string toolbox_val(const char* id, const char* fallback = "0") {
  std::string value = resolve_toolbox_control_value(id);
  return value.empty() ? fallback : value;
}

#include "aniketos_rows.inc"

void append_toolbox_pkg_group(ps5ui::Group& g) {
  g.link("id_game_package_installer", toolbox_i18n::tr("pkg.installer"),
         "PkgInstaller/data/pkginstaller.xml",
         toolbox_i18n::tr("pkg.installer.sub"))
      .link("id_game_add_content_manager", toolbox_i18n::tr("pkg.add_content"),
            "Addcontent/data/addcontent.xml",
            toolbox_i18n::tr("pkg.add_content.sub"))
      .link("id_plugins", toolbox_i18n::tr("plugins.link"), "plugins.xml",
            toolbox_i18n::tr("plugins.link.sub"), kIconPlugins);
}

void append_toolbox_game_group(ps5ui::Group& g) {
  g.link("id_cheats", toolbox_i18n::tr("cheats.link"), "cheats.xml",
         toolbox_i18n::tr("cheats.link.sub"), kIconCheats)
      .link("id_kbm", toolbox_i18n::tr("kbm.link"), "kbm.xml",
            toolbox_i18n::tr("kbm.link.sub"), kIconGame)
      .link("id_sprx", toolbox_i18n::tr("sprx.link"), "sprx.xml",
            toolbox_i18n::tr("sprx.link.sub"), kIconPlugins)
      .group("id_cheats_visual_opts", toolbox_i18n::tr("cheats.visual_menu"),
             append_cheats_visual_options,
             toolbox_i18n::tr("cheats.visual_menu.sub"), kIconCheats)
      .button("id_download_cheats", toolbox_i18n::tr("cheats.repo.download"),
              toolbox_i18n::tr("cheats.repo.download.desc"), std::nullopt,
              kIconDownload, ps5ui::Style::None,
              toolbox_i18n::tr("cheats.repo.download.confirm"),
              toolbox_i18n::tr("cheats.repo.download.confirm_phrase"));
}

void append_toolbox_network_group(ps5ui::Group& g) {
  Activator activator(true);
  std::optional<std::string> remote_play_alert;
  if (!activator.Valid()) {
    remote_play_alert = toolbox_i18n::tr("account.error.read");
  } else if (activator.IsNotActivated()) {
    remote_play_alert =
        std::string(toolbox_i18n::tr("account.status.not_activated")) + "\n" +
        toolbox_i18n::tr("group.network") + " > " +
        toolbox_i18n::tr("account.link") + "\n" +
        toolbox_i18n::tr("account.link.sub");
  }

  if (remote_play_alert) {
    g.button("id_remote_play", toolbox_i18n::tr("remote_play.title"),
             toolbox_i18n::tr("remote_play.sub"), std::nullopt, std::nullopt,
             ps5ui::Style::None, std::move(remote_play_alert),
             toolbox_i18n::tr("account.activate.confirm_phrase"));
  } else {
    g.link("id_remote_play", toolbox_i18n::tr("remote_play.title"),
           "remote_play.xml", toolbox_i18n::tr("remote_play.sub"));
  }
}

std::string labeled_text(const char* key, const std::string& value) {
  return std::string(toolbox_i18n::tr(key)) + ": " + value;
}

void append_toolbox_x5guard_diag_group(ps5ui::Group& g) {
  OrbisKernelSwVersion firmware{};
  const std::string fw = AniketosShell::Firmware::Read(firmware)
                             ? AniketosShell::Firmware::Short(firmware)
                             : std::string();
  std::string missing = X5Guard::Diag::MissingComponents();
  const std::string general = toolbox_i18n::tr("x5guard.diag.general");
  for (size_t at = missing.find("unscoped"); at != std::string::npos;
       at = missing.find("unscoped", at + general.size()))
    missing.replace(at, 8, general);
  g.label("id_x5guard_diag_info", toolbox_i18n::tr("x5guard.diag.info"),
          ps5ui::Style::Center)
      .label("id_x5guard_diag_firmware",
             labeled_text("x5guard.diag.firmware", fw.empty() ? "?" : fw))
      .label("id_x5guard_diag_hits",
             labeled_text("x5guard.diag.hits",
                          std::to_string(X5Guard::Diag::Hits())))
      .label("id_x5guard_diag_misses",
             labeled_text("x5guard.diag.misses",
                          std::to_string(X5Guard::Diag::Misses())))
      .label("id_x5guard_diag_components",
             labeled_text(
                 "x5guard.diag.components",
                 missing.empty()
                     ? std::string(toolbox_i18n::tr("x5guard.diag.none"))
                     : missing))
      .label("id_x5guard_diag_path",
             labeled_text("x5guard.diag.report_path",
                          ANIKETOS_DIST_DATA_ROOT "/x5guard_diag.json"))
      .toggle("id_x5guard_diag_auto", toolbox_i18n::tr("x5guard.diag.auto"),
              toolbox_on("id_x5guard_diag_auto"),
              toolbox_i18n::tr("x5guard.diag.auto.sub"))
      .button("id_x5guard_diag_write", toolbox_i18n::tr("x5guard.diag.write"),
              toolbox_i18n::tr("x5guard.diag.write.sub"), std::nullopt,
              kIconDebug)
      .button("id_x5guard_diag_send", toolbox_i18n::tr("x5guard.diag.send"),
              toolbox_i18n::tr("x5guard.diag.send.sub"), std::nullopt,
              kIconNetwork);
}

void append_toolbox_x5guard_dump_group(ps5ui::Group& g) {
  unsigned long long bytes = 0;
  int files = 0;
  const std::string usage =
      X5Guard::Dumper::FolderUsage(&bytes, &files)
          ? toolbox_i18n::format("x5guard.dump.size_fmt",
                                 static_cast<double>(bytes) / (1024.0 * 1024.0),
                                 files)
          : std::string(toolbox_i18n::tr("x5guard.dump.size_unknown"));
  g.label("id_x5guard_dump_info", toolbox_i18n::tr("x5guard.dump.info"),
          ps5ui::Style::Center)
      .toggle("id_x5guard_dump", toolbox_i18n::tr("x5guard.dump.toggle"),
              toolbox_on("id_x5guard_dump"),
              toolbox_i18n::tr("x5guard.dump.toggle.sub"))
      .button("id_x5guard_dump_now", toolbox_i18n::tr("x5guard.dump.now"),
              toolbox_i18n::tr("x5guard.dump.now.sub"), std::nullopt,
              kIconDebug)
      .label("id_x5guard_dump_folder",
             labeled_text("x5guard.dump.folder", X5Guard::Dumper::Folder()))
      .label("id_x5guard_dump_count",
             labeled_text("x5guard.dump.count",
                          std::to_string(X5Guard::Dumper::SavedCount())))
      .label("id_x5guard_dump_size",
             labeled_text("x5guard.dump.size", usage))
      .button("id_x5guard_dump_send", toolbox_i18n::tr("x5guard.dump.send"),
              toolbox_i18n::tr("x5guard.dump.send.sub"), std::nullopt,
              kIconNetwork)
      .button("id_x5guard_dump_delete", toolbox_i18n::tr("x5guard.dump.delete"),
              toolbox_i18n::tr("x5guard.dump.delete.sub"), std::nullopt,
              std::nullopt, ps5ui::Style::None,
              toolbox_i18n::tr("x5guard.dump.delete.confirm"),
              toolbox_i18n::confirm_phrase());
}

std::string x5guard_dns_status(std::string& requests) {
  requests.clear();
  if (!g_settings.x5guard_dns)
    return toolbox_i18n::tr("x5guard.dns.off");
  onion_cjson::Root root(
      read_file_to_string(ANIKETOS_DIST_USER_DATA_ROOT "/x5guard_dns.json"));
  const std::string state =
      root ? onion_cjson::string_item(root.get(), "state", "") : std::string();
  if (state == "running") {
    requests = toolbox_i18n::format(
        "x5guard.dns.requests_fmt",
        onion_cjson::int_item(root.get(), "requests", 0),
        onion_cjson::int_item(root.get(), "blocked", 0));
    return toolbox_i18n::format(
        "x5guard.dns.running_fmt",
        onion_cjson::string_item(root.get(), "bind", "127.0.0.1"),
        onion_cjson::int_item(root.get(), "rules", 0));
  }
  if (state == "busy") {
    const std::string holder =
        onion_cjson::string_item(root.get(), "holder", "");
    if (holder.empty())
      return toolbox_i18n::tr("x5guard.dns.busy");
    return toolbox_i18n::format("x5guard.dns.busy_fmt", holder.c_str());
  }
  if (state == "failed")
    return toolbox_i18n::format("x5guard.dns.failed_fmt",
                                onion_cjson::int_item(root.get(), "error", 0));
  return toolbox_i18n::tr("x5guard.dns.starting");
}

void append_toolbox_x5guard_group(ps5ui::Group& g) {
  const std::string last = X5Guard::LastBlocked();
  std::string dns_requests;
  const std::string dns_status = x5guard_dns_status(dns_requests);
  g.label("id_x5guard_info", toolbox_i18n::tr("x5guard.sub"),
          ps5ui::Style::Center)
      .toggle("id_x5guard_psn_blocker", toolbox_i18n::tr("x5guard.psn_blocker"),
              toolbox_on("id_x5guard_psn_blocker"),
              toolbox_i18n::tr("x5guard.psn_blocker.sub"), std::nullopt,
              kIconNetwork)
      .toggle("id_x5guard_alerts", toolbox_i18n::tr("x5guard.alerts"),
              toolbox_on("id_x5guard_alerts"),
              toolbox_i18n::tr("x5guard.alerts.sub"))
      .label("id_x5guard_blocked_count",
             labeled_text("x5guard.blocked_count",
                          std::to_string(X5Guard::BlockedCount())))
      .label("id_x5guard_last_blocked",
             labeled_text("x5guard.last_blocked",
                          last.empty()
                              ? std::string(toolbox_i18n::tr("x5guard.none"))
                              : last))
      .toggle("id_x5guard_dns", toolbox_i18n::tr("x5guard.dns"),
              toolbox_on("id_x5guard_dns"),
              toolbox_i18n::tr("x5guard.dns.sub"), std::nullopt, kIconNetwork)
      .label("id_x5guard_dns_status",
             labeled_text("x5guard.dns.status", dns_status));
  if (!dns_requests.empty())
    g.label("id_x5guard_dns_requests",
            labeled_text("x5guard.dns.requests", dns_requests));
  g.label("id_x5guard_dns_rules",
          labeled_text("x5guard.dns.rules",
                       ANIKETOS_DIST_DATA_ROOT "/x5guard_dns.ini"))
      .group(
          "id_x5guard_diag", toolbox_i18n::tr("x5guard.diag.title"),
          [](ps5ui::Group& d) { append_toolbox_x5guard_diag_group(d); },
          toolbox_i18n::tr("x5guard.diag.sub"), kIconDebug,
          "id_x5guard_diag_write")
      .group(
          "id_x5guard_dump_group", toolbox_i18n::tr("x5guard.dump.title"),
          [](ps5ui::Group& d) { append_toolbox_x5guard_dump_group(d); },
          toolbox_i18n::tr("x5guard.dump.sub"), kIconDebug, "id_x5guard_dump");
}

void append_toolbox_display_group(ps5ui::Group& g) {
  g.group(
       "id_overlay_opts", toolbox_i18n::tr("overlay.group"),
       [](ps5ui::Group& o) {
         o.toggle("id_overlay_enabled", toolbox_i18n::tr("overlay.enabled"),
                  toolbox_on("id_overlay_enabled"), std::nullopt,
                  toolbox_i18n::tr("overlay.enabled.desc"))
             .toggle("id_overlay_background",
                     toolbox_i18n::tr("overlay.background"),
                     toolbox_on("id_overlay_background"), std::nullopt,
                     toolbox_i18n::tr("overlay.background.desc"))
             .list("id_overlay_change_pos", toolbox_i18n::tr("overlay.pos"),
                   [](ps5ui::ListBuilder& L) {
                     L.item("id_overlay_pos_1",
                            toolbox_i18n::tr("overlay.pos.top"), "0")
                         .item("id_overlay_pos_3",
                               toolbox_i18n::tr("overlay.pos.bottom"), "2");
                   },
                   toolbox_i18n::tr("overlay.pos.sub"),
                   toolbox_val("id_overlay_change_pos"))
             .list("id_overlay_align", toolbox_i18n::tr("overlay.align"),
                   [](ps5ui::ListBuilder& L) {
                     L.item("id_overlay_align_left",
                            toolbox_i18n::tr("overlay.align.left"), "0")
                         .item("id_overlay_align_center",
                               toolbox_i18n::tr("overlay.align.center"), "1")
                         .item("id_overlay_align_right",
                               toolbox_i18n::tr("overlay.align.right"), "2");
                   },
                   toolbox_i18n::tr("overlay.align.sub"),
                   toolbox_val("id_overlay_align"))
             .list("id_overlay_font_size", toolbox_i18n::tr("overlay.font"),
                   [](ps5ui::ListBuilder& L) {
                     L.item("id_overlay_font_small",
                            toolbox_i18n::tr("overlay.font.small"), "0")
                         .item("id_overlay_font_medium",
                               toolbox_i18n::tr("overlay.font.medium"), "1")
                         .item("id_overlay_font_large",
                               toolbox_i18n::tr("overlay.font.large"), "2");
                   },
                   toolbox_i18n::tr("overlay.font.sub"),
                   toolbox_val("id_overlay_font_size"))
             .link("id_overlay_items", toolbox_i18n::tr("overlay.items"),
                   "overlay_metrics.xml",
                   toolbox_i18n::tr("overlay.items.sub"));
       },
       toolbox_i18n::tr("overlay.group.sub"), kIconOverlay,
       "id_overlay_enabled")
      .toggle("id_disp_titleids", toolbox_i18n::tr("disp_tids"),
              toolbox_on("id_disp_titleids"), toolbox_i18n::tr("disp_tids.sub"),
              std::nullopt, kIconTitleId)
      .toggle("id_custom_game_opts", toolbox_i18n::tr("game_opts.toggle"),
              toolbox_on("id_custom_game_opts"),
              toolbox_i18n::tr("game_opts.toggle.sub"), std::nullopt,
              kIconMenuOption);
}

void append_toolbox_account_group(ps5ui::Group& g) {
  g.link("id_account_activation", toolbox_i18n::tr("account.link"),
         "account.xml", toolbox_i18n::tr("account.link.sub"));
}

void append_toolbox_system_group(ps5ui::Group& g) {
  g.group(
       "id_group_fan", toolbox_i18n::tr("fan.group"),
       [](ps5ui::Group& f) {
         f.toggle("id_enable_fan_speed", toolbox_i18n::tr("fan.enable"),
                  toolbox_on("id_enable_fan_speed"),
                  toolbox_i18n::tr("fan.enable.sub"))
             .text_field("id_fan_speed", toolbox_i18n::tr("fan.threshold"),
                         toolbox_i18n::tr("fan.threshold.sub"), "number", "2",
                         "2", std::nullopt, std::nullopt, std::nullopt,
                         toolbox_val("id_fan_speed", ""));
       },
       toolbox_i18n::tr("fan.group.sub"), kIconFan, "id_enable_fan_speed")
      .link("id_bt_audio", toolbox_i18n::tr("bt_audio.title"), "bt_audio.xml",
            toolbox_i18n::tr("bt_audio.sub"), kIconSettings)
      .group(
          "id_rest_mode", toolbox_i18n::tr("rest.group"),
          [](ps5ui::Group& r) {
            r.text_field("id_rest_1", toolbox_i18n::tr("rest.delay"),
                         toolbox_i18n::tr("rest.delay.sub"), "number", "1",
                         "3", std::nullopt, std::nullopt, std::nullopt,
                         toolbox_val("id_rest_1", ""));
          },
          toolbox_i18n::tr("rest.group.sub"), kIconRestMode, "id_rest_1")
      .link("id_external_hdd", toolbox_i18n::tr("hdd.external"),
            "DebugSettings/data/debug_settings_external_hdd.xml",
            toolbox_i18n::tr("hdd.external.sub"), kIconHardDrive)
      .link("id_licenseactivation", toolbox_i18n::tr("license.bd"),
            "DebugSettings/data/debug_settings_licenseactivation.xml",
            toolbox_i18n::tr("license.bd.sub"), kIconDiscLicense);
}

void append_toolbox_preferences_group(ps5ui::Group& g) {
  g.list("id_start_opt", toolbox_i18n::tr("startup.open_after_load"),
         [](ps5ui::ListBuilder& L) {
           L.item("id_start_opt_none", toolbox_i18n::tr("startup.none"), "0")
               .item("id_start_opt_home_menu",
                     toolbox_i18n::tr("startup.home_menu"), "1");
         },
         toolbox_i18n::tr("startup.open_after_load.sub"),
         toolbox_val("id_start_opt", "0"),
         toolbox_i18n::tr("startup.open_after_load.confirm"),
         toolbox_i18n::tr("startup.open_after_load.confirm_phrase"))
      .list("id_ui_lang", toolbox_i18n::tr("lang.list"),
         [](ps5ui::ListBuilder& L) {
           L.item("id_ui_lang_system", toolbox_i18n::tr("lang.system"), "0")
               .item("id_ui_lang_zh", toolbox_i18n::tr("lang.zh"), "1")
               .item("id_ui_lang_zh_hant", toolbox_i18n::tr("lang.zh_hant"), "4")
               .item("id_ui_lang_en", toolbox_i18n::tr("lang.en"), "2")
               .item("id_ui_lang_ja", toolbox_i18n::tr("lang.ja"), "5")
               .item("id_ui_lang_ko", toolbox_i18n::tr("lang.ko"), "8")
               .item("id_ui_lang_fr", toolbox_i18n::tr("lang.fr"), "6")
               .item("id_ui_lang_de", toolbox_i18n::tr("lang.de"), "7")
               .item("id_ui_lang_it", toolbox_i18n::tr("lang.it"), "11")
               .item("id_ui_lang_es", toolbox_i18n::tr("lang.es"), "9")
               .item("id_ui_lang_pt_br", toolbox_i18n::tr("lang.pt_br"), "10")
               .item("id_ui_lang_pl", toolbox_i18n::tr("lang.pl"), "13")
               .item("id_ui_lang_ru", toolbox_i18n::tr("lang.ru"), "12")
               .item("id_ui_lang_ar", toolbox_i18n::tr("lang.ar"), "3")
               .item("id_ui_lang_th", toolbox_i18n::tr("lang.th"), "14");
         },
         toolbox_i18n::tr("lang.list.sub"), toolbox_val("id_ui_lang", "0"))
      .list("id_toolbox_shortcut", toolbox_i18n::tr("sc.toolbox"),
            [](ps5ui::ListBuilder& L) {
              L.item("id_toolbox_shortcut_0", toolbox_i18n::tr("sc.off"), "0")
                  .item("id_toolbox_shortcut_1", toolbox_i18n::tr("sc.l2_r3"),
                        "1")
                  .item("id_toolbox_shortcut_2",
                        toolbox_i18n::tr("sc.long_share"), "2")
                  .item("id_toolbox_shortcut_3", toolbox_i18n::tr("sc.share"),
                        "3");
            },
            toolbox_i18n::tr("sc.toolbox.sub"),
            toolbox_val("id_toolbox_shortcut"))
      .list("id_cheats_shortcut", toolbox_i18n::tr("sc.cheats"),
            [](ps5ui::ListBuilder& L) {
              L.item("id_cheats_shortcut_0", toolbox_i18n::tr("sc.off"), "0")
                  .item("id_cheats_shortcut_1", toolbox_i18n::tr("sc.r3_l3"),
                        "1")
                  .item("id_cheats_shortcut_2", toolbox_i18n::tr("sc.l2_tri"),
                        "2")
                  .item("id_cheats_shortcut_3",
                        toolbox_i18n::tr("sc.long_options"), "3")
                  .item("id_cheats_shortcut_4",
                        toolbox_i18n::tr("sc.long_share"), "4")
                  .item("id_cheats_shortcut_5", toolbox_i18n::tr("sc.share"),
                        "5");
            },
            toolbox_i18n::tr("sc.cheats.sub"), toolbox_val("id_cheats_shortcut"))
      .list("id_cheats_mirror", toolbox_i18n::tr("cheats.repo.mirror"),
            [](ps5ui::ListBuilder& L) {
              L.item("id_cheats_mirror_auto",
                     toolbox_i18n::tr("cheats.repo.mirror.auto"), "0")
                  .item("id_cheats_mirror_github",
                        toolbox_i18n::tr("cheats.repo.mirror.github"), "1")
                  .item("id_cheats_mirror_cnb",
                        toolbox_i18n::tr("cheats.repo.mirror.cnb"), "2");
            },
            toolbox_i18n::tr("cheats.repo.mirror.sub"),
            toolbox_val("id_cheats_mirror"));
  PinLock::AppendRows(g);
}

void append_toolbox_debug_group(ps5ui::Group& g) {
  g.toggle("id_error_reports", "Send error reports",
           toolbox_on("id_error_reports"),
           "Report failed starts and crashes to the " ANIKETOS_DIST_NAME
           " team. Console IDs, IP addresses and user names are removed.")
      .toggle("id_app_jailbreak_enabled",
              toolbox_i18n::tr("app_jailbreak.enabled"),
              toolbox_on("id_app_jailbreak_enabled"),
              toolbox_i18n::tr("app_jailbreak.enabled.sub"))
      .toggle("id_debug_jb", toolbox_i18n::tr("debug.jb"),
              toolbox_on("id_debug_jb"), toolbox_i18n::tr("debug.jb.sub"))
      .toggle("id_debug_plugins", toolbox_i18n::tr("debug.plugins"),
              toolbox_on("id_debug_plugins"),
              toolbox_i18n::tr("debug.plugins.sub"))
      .text_field("id_np_env", toolbox_i18n::tr("debug.np_env"),
                  toolbox_i18n::tr("debug.np_env.sub"), "basic_latin", "1",
                  "16", "/NP/env", toolbox_i18n::tr("debug.np_env.confirm"),
                  toolbox_i18n::tr("debug.np_env.confirm_phrase"));
}

void append_toolbox_about_group(ps5ui::Group& g) {
  const std::string build_line =
      toolbox_i18n::format("about.build", ANIKETOSHEN_VERSION);

  g.label("id_about_build", build_line, ps5ui::Style::Center)
      .group(
          "id_find_me", toolbox_i18n::tr("about.find_me"), append_find_me_rows,
          toolbox_i18n::tr("about.find_me.sub"), kIconAbout)
      .group(
          "id_onionhen_credits", toolbox_i18n::tr("about.credits"),
          [](ps5ui::Group& c) {
            const std::string ver =
                std::string("\xE2\x98\x85 " ANIKETOS_DIST_NAME " 2.0");
            c.label("id_about_version", ver, ps5ui::Style::Center)
                .label("id_credit_andriushka",
                       "\xE2\x98\x85 " ANIKETOS_DIST_NAME
                       " : Andriushka.exe & AlexZero",
                       ps5ui::Style::Center)
                .label("id_about_lineage_0",
                       toolbox_i18n::tr("about.lineage.onionhen"),
                       ps5ui::Style::Center)
                .label("id_about_lineage_1",
                       toolbox_i18n::tr("about.lineage.etahen"),
                       ps5ui::Style::Center)
                .label("id_about_lineage_2",
                       toolbox_i18n::tr("about.lineage.goldhen"),
                       ps5ui::Style::Center)
                .label("id_about_more", toolbox_i18n::tr("about.more"),
                       ps5ui::Style::Center);
          },
          toolbox_i18n::tr("about.credits.sub"), kIconThanks)
      .group(
          "id_inc_project", toolbox_i18n::tr("about.projects"),
          [](ps5ui::Group& p) {
            p.label("id_project_info", toolbox_i18n::tr("about.projects.info"),
                    ps5ui::Style::Center)
                .label("id_project_0",
                       ANIKETOS_DIST_LEGACY_NAME " — " ANIKETOS_DIST_UPSTREAM_URL,
                       ps5ui::Style::Center)
                .label("id_project_1",
                       "etaHEN — https://github.com/LightningMods/etaHEN",
                       ps5ui::Style::Center)
                .label("id_project_2",
                       "PS5 Payload Dev SDK — "
                       "https://github.com/ps5-payload-dev/sdk",
                       ps5ui::Style::Center)
                .label("id_project_3",
                       "PS5 Payload Dev elfldr — "
                       "https://github.com/ps5-payload-dev/elfldr",
                       ps5ui::Style::Center)
                .label("id_project_4",
                       "libhijacker (astrelsky) — "
                       "https://github.com/astrelsky/libhijacker",
                       ps5ui::Style::Center)
                .label("id_project_5",
                       "NineS (buzzer-re) — "
                       "https://github.com/buzzer-re/NineS",
                       ps5ui::Style::Center)
                .label("id_project_6",
                       "kstuff-ng (sleirsgoevy / EchoStretch) – "
                       "https://github.com/EchoStretch/kstuff-ng",
                       ps5ui::Style::Center)
                .label("id_project_7",
                       "cJSON — https://github.com/DaveGamble/cJSON",
                       ps5ui::Style::Center)
                .label("id_project_8",
                       "7-Zip LZMA SDK — https://www.7-zip.org/sdk.html",
                       ps5ui::Style::Center)
                .label("id_project_9",
                       "miniz / Keystone (cheats engine)",
                       ps5ui::Style::Center)
                .label("id_project_poords4",
                       "PoorDS4 (ItsBlurf), Ghostcontrol (StonedModder) - "
                       "https://github.com/ItsBlurf/PoorDS4",
                       ps5ui::Style::Center)
                .label("id_project_hearbridge",
                       "HearBridge-PS5 (X-F1REBALL-X) - "
                       "https://github.com/X-F1REBALL-X/HearBridge-PS5",
                       ps5ui::Style::Center)
                .label("id_project_nanodns",
                       "nanoDNS (drakmor) - "
                       "https://github.com/drakmor/nanoDNS",
                       ps5ui::Style::Center)
                .label("id_project_nexhen", "NexHEN modules",
                       ps5ui::Style::Center);
          },
          toolbox_i18n::tr("about.projects.sub"), kIconProject);
}

}

void generate_toolbox_xml(std::string& new_xml) {
  ps5ui::Page page("id_debug_settings", toolbox_i18n::tr("root.title"));
  page.root_focus("id_hen_update");

  page.link("id_hen_update", toolbox_i18n::tr("hen_update.entry"),
            "hen_update.xml", toolbox_i18n::tr("hen_update.sub"), kIconUpdate)
      .link("id_payload_manager", toolbox_i18n::tr("payload_center.title"),
            "pldc_center.xml", toolbox_i18n::tr("payload_manager.sub"),
            kIconPlugins)
      .link("id_connect", toolbox_i18n::tr("connect.title"), "connect.xml",
            toolbox_i18n::tr("connect.sub"), kIconNetwork)
      .group(
          "id_group_pkg", toolbox_i18n::tr("group.pkg"),
          [](ps5ui::Group& g) { append_toolbox_pkg_group(g); },
          toolbox_i18n::tr("group.pkg.sub"), kIconPkg,
          "id_game_package_installer")
      .group(
          "id_group_game", toolbox_i18n::tr("group.game"),
          [](ps5ui::Group& g) { append_toolbox_game_group(g); },
          toolbox_i18n::tr("group.game.sub"), kIconGame, "id_cheats")
      .group(
          "id_group_network", toolbox_i18n::tr("group.network"),
          [](ps5ui::Group& g) {
            append_toolbox_network_group(g);
            append_toolbox_account_group(g);
          },
          toolbox_i18n::tr("group.network.sub"), kIconAccount,
          "id_remote_play")
      .group(
          "id_group_x5guard", toolbox_i18n::tr("x5guard.title"),
          [](ps5ui::Group& g) { append_toolbox_x5guard_group(g); },
          toolbox_i18n::tr("x5guard.sub"), kIconNetwork,
          "id_x5guard_psn_blocker")
      .group(
          "id_group_display", toolbox_i18n::tr("group.display"),
          [](ps5ui::Group& g) { append_toolbox_display_group(g); },
          toolbox_i18n::tr("group.display.sub"), kIconMonitor,
          "id_overlay_opts")
      .group(
          "id_group_system", toolbox_i18n::tr("group.system"),
          [](ps5ui::Group& g) { append_toolbox_system_group(g); },
          toolbox_i18n::tr("group.system.sub"), kIconSettings, "id_group_fan")
      .group(
          "id_group_preferences", toolbox_i18n::tr("group.preferences"),
          [](ps5ui::Group& g) { append_toolbox_preferences_group(g); },
          toolbox_i18n::tr("group.preferences.sub"), kIconShortcuts,
          "id_start_opt")
      .group(
          "id_group_debug", toolbox_i18n::tr("group.debug"),
          [](ps5ui::Group& g) { append_toolbox_debug_group(g); },
          toolbox_i18n::tr("group.debug.sub"), kIconDebug,
          "id_app_jailbreak_enabled")
      .group(
          "id_onionhen_credit_options", toolbox_i18n::tr("group.about"),
          [](ps5ui::Group& g) { append_toolbox_about_group(g); },
          toolbox_i18n::tr("group.about.sub"), kIconAbout, std::nullopt,
          ps5ui::Style::Center);

  new_xml = page.build();
}
