/* Copyright (C) 2025 OnionHEN / LightningMods */

#pragma once

#include "toolbox_route.hpp"

#include <string_view>

namespace toolbox {

enum class OnPressDomain : unsigned char {
  PassThrough = 0,
  Root,
  Payloads,
  PayloadConfig,
  Sprx,
  Plugins,
  PluginConfig,
  AutoPayloads,
  Cheats,
  Account,
  Progress,
  RemotePlay,
  DynamicPlugin,
  PayloadCenter,
  Update,
  Connect,
};

constexpr OnPressDomain onpress_domain_for_page(Page page) {
  switch (page) {
  case Page::DebugSettings:
  case Page::OverlayMetrics:
  case Page::OverlayMetricConfig:
  case Page::Kbm:
  case Page::BtAudio:
  case Page::FolderSort:
    return OnPressDomain::Root;
  case Page::PayloadCenter:
  case Page::Payloads:
  case Page::PayloadAutostart:
  case Page::PayloadAdd:
  case Page::PayloadBrowse:
  case Page::PayloadDetail:
  case Page::PayloadSettings:
  case Page::PayloadIncluded:
  case Page::PayloadPostInstall:
    return OnPressDomain::PayloadCenter;
  case Page::PayloadConfig:
    return OnPressDomain::PayloadConfig;
  case Page::Sprx:
  case Page::SprxConfig:
    return OnPressDomain::Sprx;
  case Page::Plugins:
    return OnPressDomain::Plugins;
  case Page::PluginConfig:
    return OnPressDomain::PluginConfig;
  case Page::AutoPayloads:
    return OnPressDomain::AutoPayloads;
  case Page::Cheats:
    return OnPressDomain::Cheats;
  case Page::Account:
    return OnPressDomain::Account;
  case Page::CheatProgress:
  case Page::PluginProgress:
  case Page::PayloadProgress:
    return OnPressDomain::Progress;
  case Page::RemotePlay:
    return OnPressDomain::RemotePlay;
  case Page::DynamicPlugin:
    return OnPressDomain::DynamicPlugin;
  case Page::HenUpdate:
  case Page::HenUpdateOptions:
  case Page::HenUpdateReleases:
  case Page::HenUpdateProgress:
    return OnPressDomain::Update;
  case Page::Connect:
    return OnPressDomain::Connect;
  case Page::None:
  case Page::SuperuserPass:
  case Page::RedirectOgDebug:
    return OnPressDomain::PassThrough;
  }
  return OnPressDomain::PassThrough;
}

constexpr bool toolbox_owns_settings_page(Page page) {
  return onpress_domain_for_page(page) != OnPressDomain::PassThrough;
}

inline bool is_settings_xml_resource(std::string_view resource) {
  constexpr std::string_view suffix = ".xml";
  return resource.size() >= suffix.size() &&
         resource.substr(resource.size() - suffix.size()) == suffix;
}

inline bool resource_updates_active_page(Page resolved_page,
                                         std::string_view resource) {
  return resolved_page != Page::None || is_settings_xml_resource(resource);
}

inline Page active_page_after_resource(Page current_page, Page resolved_page,
                                       std::string_view resource) {
  return resource_updates_active_page(resolved_page, resource) ? resolved_page
                                                               : current_page;
}

}
