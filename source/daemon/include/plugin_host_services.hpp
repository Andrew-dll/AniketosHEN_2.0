#pragma once

#include <aniketos/plugin_session.hpp>
#include <aniketos/plugin_ui.hpp>

#include <cstdint>
#include <map>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

namespace aniketos::daemon::plugin_host {

class ConfigStore {
public:
  explicit ConfigStore(std::string root);

  plugin_ui::Status get(std::string_view owner, std::string_view key,
                        std::vector<uint8_t> &value);
  plugin_ui::Status set(std::string_view owner, std::string_view key,
                        std::string_view value);

private:
  std::string path_for(std::string_view owner) const;
  void load(std::string_view owner);
  bool save(std::string_view owner);

  std::string root_;
  mutable std::mutex mutex_;
  std::map<std::string, std::map<std::string, std::string>> cache_;
};

class PluginHostServices final : public plugin_session::HostServices {
public:
  explicit PluginHostServices(ConfigStore &store);

  plugin_ui::Status log(std::string_view owner, uint32_t level,
                        std::string_view message) override;
  plugin_ui::Status notify(std::string_view owner,
                           std::string_view message) override;
  plugin_ui::Status config_get(std::string_view owner, std::string_view key,
                               std::vector<uint8_t> &value) override;
  plugin_ui::Status config_set(std::string_view owner, std::string_view key,
                               std::string_view value) override;

private:
  ConfigStore &store_;
};

PluginHostServices &host_services();

}
