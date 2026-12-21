/* Copyright (C) 2026 AniketosHEN */
#pragma once

#include <aniketos/sprx_catalog.hpp>

#include <string>
#include <string_view>
#include <vector>

namespace aniketos::daemon::backend {

struct AutoloadPlan {
  std::vector<::aniketos::sprx::SprxManifestEntry> modules;
  std::vector<std::string> elfs;
};

void init_plugin_backend();
AutoloadPlan plan_autoload_plugins(std::string_view title_id);

}
