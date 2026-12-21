/* Copyright (C) 2025 OnionHEN / LightningMods */
#pragma once

#include "onpress.hpp"
#include "onpress_policy.hpp"
#include "toolbox_route.hpp"

#include <string>

bool toolbox_render_page(const toolbox::RouteResult &route,
                         const std::string &resource, bool cheats_shortcut,
                         bool cheats_shortcut_not_open, std::string &xml);

OnPressResult dispatch_toolbox_press(toolbox::OnPressDomain domain,
                                     OnPressContext &ctx);
