/* Copyright (C) 2025 OnionHEN / LightningMods */

#include "toolbox_route.hpp"

#include "plugins_registry.hpp"

namespace toolbox {

RouteResult resolve_resource(const RouteInput &in) {
  RouteResult out{};

  if (in.resource == kOgDebugXml) {
    out.page = Page::RedirectOgDebug;
    return out;
  }

  RouteFlags &flags = out.flags;
  flags.is_payloads = in.resource == in.names.payloads_xml;
  flags.is_debug_settings = in.resource == in.names.debug_settings_xml;
  flags.is_cheats = in.resource == in.names.cheats_xml;
  flags.is_auto_payload = in.resource == kAutoPayloadsXml;
  flags.is_plugins = in.resource == kPluginsXml;
  flags.is_sprx = in.resource == kSprxXml;
  flags.is_sprx_config = parse_sprx_config_resource(in.resource, nullptr);
  flags.is_payload_config = parse_payload_config_resource(in.resource, nullptr);
  flags.is_overlay_metrics = in.resource == kOverlayMetricsXml;
  flags.is_overlay_metric = parse_overlay_metric_resource(in.resource, nullptr);
  flags.is_plugin_config =
      aniketos::plugins::find_by_config_xml_resource(in.resource) != nullptr ||
      parse_external_plugin_config_resource(in.resource, nullptr);
  flags.is_account = in.resource == kAccountXml;
  flags.is_cheat_progress = in.resource == kCheatProgressXml;
  flags.is_plugin_progress = in.resource == kPluginProgressXml;
  flags.is_remote_play = in.resource == kRemotePlayXml;
  flags.is_su_menu = in.resource == kSuperuserXml;
  flags.is_connect = in.resource == kConnectXml;

  const PayloadCenterPage payload_center =
      parse_payload_center_resource(in.resource);
  flags.is_payload_center = payload_center == PayloadCenterPage::Center;
  flags.is_payload_autostart = payload_center == PayloadCenterPage::Autostart;
  flags.is_payload_add = payload_center == PayloadCenterPage::AddPayload;
  flags.is_payload_browse = payload_center == PayloadCenterPage::Browse;
  flags.is_payload_detail = payload_center == PayloadCenterPage::Detail;
  flags.is_payload_settings = payload_center == PayloadCenterPage::Settings;
  flags.is_payload_included = payload_center == PayloadCenterPage::Included;
  flags.is_payload_post_install =
      payload_center == PayloadCenterPage::PostInstall;
  flags.is_payload_progress = payload_center == PayloadCenterPage::Progress;

  const UpdatePage update = parse_update_resource(in.resource);
  flags.is_hen_update = update == UpdatePage::Hub;
  flags.is_hen_update_options = update == UpdatePage::Options;
  flags.is_hen_update_releases = update == UpdatePage::Releases;
  flags.is_hen_update_progress = update == UpdatePage::Progress;

  if (in.cheats_shortcut || in.cheats_shortcut_not_open) {
    flags.is_debug_settings = false;
    flags.is_cheats = true;
    out.shortcut_forced_cheats = true;
  }

  if (flags.is_debug_settings) {
    out.page = Page::DebugSettings;
  } else if (flags.is_payloads) {
    out.page = Page::Payloads;
  } else if (flags.is_payload_config) {
    out.page = Page::PayloadConfig;
  } else if (flags.is_overlay_metrics) {
    out.page = Page::OverlayMetrics;
  } else if (flags.is_overlay_metric) {
    out.page = Page::OverlayMetricConfig;
  } else if (flags.is_plugins) {
    out.page = Page::Plugins;
  } else if (flags.is_sprx) {
    out.page = Page::Sprx;
  } else if (flags.is_sprx_config) {
    out.page = Page::SprxConfig;
  } else if (flags.is_plugin_config) {
    out.page = Page::PluginConfig;
  } else if (flags.is_cheats) {
    out.page = Page::Cheats;
    out.clear_cheat_shortcuts_after = true;
  } else if (flags.is_auto_payload) {
    out.page = Page::AutoPayloads;
  } else if (flags.is_account) {
    out.page = Page::Account;
  } else if (flags.is_cheat_progress) {
    out.page = Page::CheatProgress;
  } else if (flags.is_plugin_progress) {
    out.page = Page::PluginProgress;
  } else if (flags.is_remote_play) {
    out.page = Page::RemotePlay;
  } else if (is_kbm_resource(in.resource)) {
    out.page = Page::Kbm;
  } else if (flags.is_su_menu) {
    out.page = Page::SuperuserPass;
  } else if (flags.is_payload_center) {
    out.page = Page::PayloadCenter;
  } else if (flags.is_payload_autostart) {
    out.page = Page::PayloadAutostart;
  } else if (flags.is_payload_add) {
    out.page = Page::PayloadAdd;
  } else if (flags.is_payload_browse) {
    out.page = Page::PayloadBrowse;
  } else if (flags.is_payload_detail) {
    out.page = Page::PayloadDetail;
  } else if (flags.is_payload_settings) {
    out.page = Page::PayloadSettings;
  } else if (flags.is_payload_included) {
    out.page = Page::PayloadIncluded;
  } else if (flags.is_payload_post_install) {
    out.page = Page::PayloadPostInstall;
  } else if (flags.is_payload_progress) {
    out.page = Page::PayloadProgress;
  } else if (flags.is_hen_update) {
    out.page = Page::HenUpdate;
  } else if (flags.is_hen_update_options) {
    out.page = Page::HenUpdateOptions;
  } else if (flags.is_hen_update_releases) {
    out.page = Page::HenUpdateReleases;
  } else if (flags.is_hen_update_progress) {
    out.page = Page::HenUpdateProgress;
  } else if (flags.is_connect) {
    out.page = Page::Connect;
  } else if (is_bt_audio_resource(in.resource)) {
    out.page = Page::BtAudio;
  } else if (is_folder_sort_resource(in.resource)) {
    out.page = Page::FolderSort;
  } else {
    out.page = Page::None;
  }

  return out;
}

}
