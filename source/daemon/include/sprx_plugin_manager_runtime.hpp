#pragma once

#include <aniketos/distribution.h>
#include <aniketos/sprx_catalog.hpp>

#include <cstdint>
#include <string_view>
#include <sys/types.h>
#include <vector>

namespace aniketos::daemon::sprx_plugins {

inline constexpr const char *kFolder = ANIKETOS_DIST_DATA_ROOT "/sprx";
inline constexpr const char *kCatalogPath =
    ANIKETOS_DIST_DATA_ROOT "/sprx/catalog.ini";
inline constexpr const char *kPluginsIniPath =
    ANIKETOS_DIST_DATA_ROOT "/plugins.ini";
inline constexpr const char *kGoldHenPluginsIniPath =
    "/data/GoldHEN/plugins.ini";
inline constexpr const char *kPluginLoaderRoot =
    ANIKETOS_DIST_DATA_ROOT "/pluginloader";

void start();
void reconcile();
std::vector<aniketos::sprx::SprxInventoryEntry> inventory();
aniketos::sprx::SprxOperationResult set_enabled(std::string_view id,
                                              bool enabled);
aniketos::sprx::SprxOperationResult remove(std::string_view id);
void on_big_app_started(pid_t pid, uint32_t app_id,
                        std::string_view title_id);
void on_big_app_exited(pid_t pid, uint32_t app_id,
                       std::string_view title_id);
void stop();

}
