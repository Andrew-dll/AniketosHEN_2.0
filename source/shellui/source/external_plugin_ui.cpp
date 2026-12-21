#include "external_plugin_ui.hpp"

#include "dynamic_ui_runtime.hpp"
#include "plugin_sprx_pages.hpp"
#include "settings_page_refresh.hpp"
#include "shellui_state.hpp"
#include "toolbox_i18n.hpp"

#include <aniketos/ipc_client.hpp>

#include <algorithm>
#include <utility>
#include <vector>

namespace aniketos::shellui::external_plugins {
namespace {

using plugin_pages::kPluginAutoStartPrefix;
using plugin_pages::kPluginDeletePrefix;
using plugin_pages::kPluginRunPrefix;
using plugin_pages::split_control_id;

bool is_truthy(std::string_view value) {
  return value == "1" || value == "true";
}

bool refresh_inventory() {
  std::vector<PluginInventoryItem> plugins;
  const bool loaded = IPC_Client::getInstance(false).ListPlugins(plugins);
  if (loaded)
    g_ui.external_plugins = std::move(plugins);
  return loaded;
}

PluginInventoryItem *find_plugin(std::string_view plugin_id) {
  const auto it = std::ranges::find(g_ui.external_plugins, plugin_id,
                                    &PluginInventoryItem::plugin_id);
  return it == g_ui.external_plugins.end() ? nullptr : &*it;
}

bool build_config_model(ps5ui::Node &model, std::string_view plugin_id) {
  const bool loaded = refresh_inventory();
  const PluginInventoryItem *plugin = loaded ? find_plugin(plugin_id) : nullptr;

  ps5ui::Page page("id_plugin_config",
                   plugin ? plugin->name : std::string(plugin_id));
  if (!loaded) {
    page.label("id_external_plugins_unavailable",
               toolbox_i18n::tr("plugins.external.unavailable"));
  } else if (!plugin) {
    page.label("id_external_plugin_missing",
               toolbox_i18n::tr("plugins.external.missing"));
  } else {
    const auto links = dynamic_ui::plugin_settings_links();
    const auto it = std::ranges::find(links, plugin_id,
                                      &dynamic_ui::PluginSettingsLink::plugin_id);
    const dynamic_ui::PluginSettingsLink *settings =
        it == links.end() ? nullptr : &*it;
    plugin_pages::fill_plugin_config(page, *plugin, settings);
  }
  model = page.root();
  return loaded;
}

}

InventoryResult append_inventory(
    ps5ui::Page &page,
    const std::vector<dynamic_ui::PluginSettingsLink> &settings) {
  InventoryResult result;
  if (!refresh_inventory()) {
    page.label("id_external_plugins_unavailable",
               toolbox_i18n::tr("plugins.external.unavailable"));
    return result;
  }
  result.available = true;
  if (g_ui.external_plugins.empty())
    return result;

  plugin_pages::append_plugin_list_links(page, g_ui.external_plugins);
  for (const dynamic_ui::PluginSettingsLink &link : settings) {
    if (find_plugin(link.plugin_id))
      result.matched_settings.push_back(link.control_id);
  }
  return result;
}

void generate_config_xml(std::string &xml_buffer, std::string_view plugin_id) {
  ps5ui::Node model;
  build_config_model(model, plugin_id);
  xml_buffer = settings::publish(
      model, [id = std::string(plugin_id)](ps5ui::Node &next) {
        return build_config_model(next, id);
      });
}

DispatchResult dispatch(std::string_view control_id, std::string_view value) {
  DispatchResult result;
  IPC_Client &client = IPC_Client::getInstance(false);
  if (split_control_id(control_id, kPluginRunPrefix, result.plugin_id, 9, 9)) {
    result.owned = true;
    const bool start = is_truthy(value);
    result.success = start ? client.StartPlugin(result.plugin_id)
                           : client.StopPlugin(result.plugin_id);
    result.action = start ? Action::Started : Action::Stopped;
    if (result.success) {
      if (PluginInventoryItem *plugin = find_plugin(result.plugin_id))
        plugin->running = start;
    }
    return result;
  }
  if (split_control_id(control_id, kPluginDeletePrefix, result.plugin_id, 9,
                       9)) {
    result.owned = true;
    result.success = client.DeletePlugin(result.plugin_id);
    result.action = Action::Deleted;
    if (result.success) {
      std::erase_if(g_ui.external_plugins,
                    [&](const PluginInventoryItem &plugin) {
                      return plugin.plugin_id == result.plugin_id;
                    });
    }
    return result;
  }
  if (split_control_id(control_id, kPluginAutoStartPrefix, result.plugin_id, 9,
                       9)) {
    result.owned = true;
    const bool enabled = is_truthy(value);
    result.success = client.SetPluginAutoStart(result.plugin_id, enabled);
    result.action = Action::AutoStartChanged;
    if (result.success) {
      if (PluginInventoryItem *plugin = find_plugin(result.plugin_id))
        plugin->auto_start = enabled;
    }
    return result;
  }
  return result;
}

}
