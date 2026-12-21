#pragma once

#include <aniketos/plugin_ui.hpp>

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace ps5ui {
class Page;
}

namespace aniketos::shellui::dynamic_ui {

using ActionSink = bool (*)(plugin_ui::Handle handle,
                            const plugin_ui::Node &node,
                            std::string_view value, void *context);

enum class DispatchResult {
  NotOwned = 0,
  Accepted,
  Unavailable,
};

struct PluginSettingsLink {
  std::string plugin_id;
  std::string control_id;
  std::string title;
  std::string resource;
  std::string description;
};

void configure(uint32_t system_version);
void replace_snapshot(plugin_ui::RegistrySnapshot snapshot);
void set_action_sink(ActionSink sink, void *context);
std::vector<PluginSettingsLink> plugin_settings_links();
void append_plugin_links(
    ps5ui::Page &page,
    const std::vector<std::string> &matched_link_ids = {});
void append_plugin_links(
    ps5ui::Page &page,
    const std::vector<PluginSettingsLink> &settings,
    const std::vector<std::string> &matched_link_ids);
bool render_resource(std::string_view resource, std::string &out_xml);
bool render_resource_detached(std::string_view resource, std::string &out_xml);
DispatchResult dispatch_control(std::string_view control_id,
                                std::string_view value);
DispatchResult dispatch_control_on(std::string_view resource,
                                   std::string_view control_id,
                                   std::string_view value);
bool resolve_control_value(std::string_view xml_control_id,
                           std::string &out_value);
bool leave_active_page();

}
