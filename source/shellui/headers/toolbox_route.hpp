/* Copyright (C) 2025 OnionHEN / LightningMods */
#pragma once

#include <string>
#include <string_view>
#include <utility>

namespace toolbox {

enum class Page : unsigned char {
  None = 0,
  DebugSettings,
  Payloads,
  PayloadCenter,
  PayloadConfig,
  OverlayMetrics,
  OverlayMetricConfig,
  Sprx,
  SprxConfig,
  Plugins,
  PluginConfig,
  Cheats,
  AutoPayloads,
  Account,
  CheatProgress,
  RemotePlay,
  DynamicPlugin,
  PluginProgress,
  SuperuserPass,
  RedirectOgDebug,
  Kbm,
  PayloadAutostart,
  PayloadAdd,
  PayloadBrowse,
  PayloadDetail,
  PayloadSettings,
  PayloadIncluded,
  PayloadPostInstall,
  PayloadProgress,
  HenUpdate,
  HenUpdateOptions,
  HenUpdateReleases,
  HenUpdateProgress,
  Connect,
  BtAudio,
  FolderSort,
};

struct ResourceNames {
  std::string_view payloads_xml;
  std::string_view debug_settings_xml;
  std::string_view cheats_xml;
};

struct RouteInput {
  std::string_view resource;
  ResourceNames names;
  bool cheats_shortcut = false;
  bool cheats_shortcut_not_open = false;
};

struct RouteFlags {
  bool is_payloads = false;
  bool is_payload_center = false;
  bool is_payload_config = false;
  bool is_overlay_metrics = false;
  bool is_overlay_metric = false;
  bool is_plugins = false;
  bool is_sprx = false;
  bool is_sprx_config = false;
  bool is_plugin_config = false;
  bool is_su_menu = false;
  bool is_debug_settings = false;
  bool is_cheats = false;
  bool is_auto_payload = false;
  bool is_account = false;
  bool is_cheat_progress = false;
  bool is_remote_play = false;
  bool is_plugin_progress = false;
  bool is_payload_autostart = false;
  bool is_payload_add = false;
  bool is_payload_browse = false;
  bool is_payload_detail = false;
  bool is_payload_settings = false;
  bool is_payload_included = false;
  bool is_payload_post_install = false;
  bool is_payload_progress = false;
  bool is_hen_update = false;
  bool is_hen_update_options = false;
  bool is_hen_update_releases = false;
  bool is_hen_update_progress = false;
  bool is_connect = false;
};

struct RouteResult {
  Page page = Page::None;
  RouteFlags flags{};
  bool shortcut_forced_cheats = false;
  bool clear_cheat_shortcuts_after = false;
};

RouteResult resolve_resource(const RouteInput &in);

constexpr bool restores_parent_on_pop(Page page) {
  return page == Page::CheatProgress || page == Page::RemotePlay ||
         page == Page::PayloadConfig || page == Page::OverlayMetricConfig ||
         page == Page::PluginConfig || page == Page::SprxConfig ||
         page == Page::DynamicPlugin || page == Page::PluginProgress ||
         page == Page::PayloadDetail || page == Page::PayloadAdd ||
         page == Page::PayloadPostInstall || page == Page::PayloadProgress ||
         page == Page::HenUpdateOptions || page == Page::HenUpdateReleases ||
         page == Page::HenUpdateProgress || page == Page::Connect ||
         page == Page::BtAudio;
}

enum class PayloadCenterPage : unsigned char {
  None = 0,
  Center,
  Autostart,
  AddPayload,
  Browse,
  Detail,
  Settings,
  Included,
  PostInstall,
  Progress,
};

inline constexpr std::string_view kAutoPayloadsXml =
    "Sce.Vsh.ShellUI.Legacy.src.Sce.Vsh.ShellUI.Settings.Plugins.auto_payloads.xml";
inline constexpr std::string_view kPluginsXml =
    "Sce.Vsh.ShellUI.Legacy.src.Sce.Vsh.ShellUI.Settings.Plugins.plugins.xml";
inline constexpr std::string_view kSprxXml =
    "Sce.Vsh.ShellUI.Legacy.src.Sce.Vsh.ShellUI.Settings.Plugins.sprx.xml";
inline constexpr std::string_view kAccountXml =
    "Sce.Vsh.ShellUI.Legacy.src.Sce.Vsh.ShellUI.Settings.Plugins.account.xml";
inline constexpr std::string_view kCheatProgressXml =
    "Sce.Vsh.ShellUI.Legacy.src.Sce.Vsh.ShellUI.Settings.Plugins.cheat_progress.xml";
inline constexpr std::string_view kPluginProgressXml =
    "Sce.Vsh.ShellUI.Legacy.src.Sce.Vsh.ShellUI.Settings.Plugins.plugin_progress.xml";
inline constexpr std::string_view kRemotePlayXml =
    "Sce.Vsh.ShellUI.Legacy.src.Sce.Vsh.ShellUI.Settings.Plugins.remote_play.xml";
inline constexpr std::string_view kConnectXml =
    "Sce.Vsh.ShellUI.Legacy.src.Sce.Vsh.ShellUI.Settings.Plugins.connect.xml";
inline constexpr std::string_view kSuperuserXml =
    "Sce.Vsh.ShellUI.Legacy.src.Sce.Vsh.ShellUI.Settings.Plugins.superuser.xml";
inline constexpr std::string_view kOgDebugXml =
    "Sce.Vsh.ShellUI.Legacy.src.Sce.Vsh.ShellUI.Settings.Plugins.og_debug.xml";
inline constexpr std::string_view kOverlayMetricsXml =
    "Sce.Vsh.ShellUI.Legacy.src.Sce.Vsh.ShellUI.Settings.Plugins.overlay_metrics.xml";

inline constexpr std::string_view kSettingsPluginsPrefix =
    "Sce.Vsh.ShellUI.Legacy.src.Sce.Vsh.ShellUI.Settings.Plugins.";
inline constexpr std::string_view kExternalPluginXmlPrefix = "plugin_";
inline constexpr std::string_view kSprxConfigXmlPrefix = "sprx_";
inline constexpr std::string_view kPayloadConfigXmlPrefix = "payload_";
inline constexpr std::string_view kOverlayMetricXmlPrefix = "overlay_";

inline bool settings_plugins_relative(std::string_view resource,
                                      std::string_view *out) {
  if (!resource.starts_with(kSettingsPluginsPrefix))
    return false;
  const std::string_view relative =
      resource.substr(kSettingsPluginsPrefix.size());
  if (relative.empty())
    return false;
  if (out)
    *out = relative;
  return true;
}

enum class UpdatePage : unsigned char {
  None = 0,
  Hub,
  Options,
  Releases,
  Progress,
};

inline UpdatePage parse_update_resource(std::string_view resource) {
  std::string_view relative;
  if (!settings_plugins_relative(resource, &relative))
    return UpdatePage::None;
  if (relative == "hen_update.xml")
    return UpdatePage::Hub;
  if (relative == "hen_update_options.xml")
    return UpdatePage::Options;
  if (relative == "hen_update_releases.xml")
    return UpdatePage::Releases;
  if (relative == "hen_update_progress.xml")
    return UpdatePage::Progress;
  return UpdatePage::None;
}

inline PayloadCenterPage parse_payload_center_resource(std::string_view resource) {
  std::string_view relative;
  if (!settings_plugins_relative(resource, &relative))
    return PayloadCenterPage::None;
  if (relative == "pldc_center.xml")
    return PayloadCenterPage::Center;
  if (relative == "pldc_autostart.xml")
    return PayloadCenterPage::Autostart;
  if (relative == "pldc_add_payload.xml")
    return PayloadCenterPage::AddPayload;
  if (relative == "pldc_browse.xml")
    return PayloadCenterPage::Browse;
  if (relative == "pldc_detail.xml")
    return PayloadCenterPage::Detail;
  if (relative == "pldc_settings.xml")
    return PayloadCenterPage::Settings;
  if (relative == "pldc_included.xml")
    return PayloadCenterPage::Included;
  if (relative == "pldc_post_install.xml")
    return PayloadCenterPage::PostInstall;
  if (relative == "pldc_progress.xml")
    return PayloadCenterPage::Progress;
  return PayloadCenterPage::None;
}

inline bool is_bt_audio_resource(std::string_view resource) {
  std::string_view relative;
  return settings_plugins_relative(resource, &relative) &&
         relative == "bt_audio.xml";
}

inline bool is_folder_sort_resource(std::string_view resource) {
  constexpr std::string_view kPrefix = "folder_sort_";
  constexpr std::string_view kSuffix = ".xml";
  std::string_view relative;
  if (!settings_plugins_relative(resource, &relative) ||
      relative.size() <= kPrefix.size() + kSuffix.size() ||
      !relative.starts_with(kPrefix) || !relative.ends_with(kSuffix))
    return false;
  const std::string_view digits = relative.substr(
      kPrefix.size(), relative.size() - kPrefix.size() - kSuffix.size());
  for (const char c : digits)
    if (c < '0' || c > '9')
      return false;
  return true;
}

inline bool is_kbm_resource(std::string_view resource) {
  std::string_view relative;
  return settings_plugins_relative(resource, &relative) &&
         (relative == "kbm.xml" ||
          (relative.starts_with("kbm-") && relative.ends_with(".xml")));
}

inline bool valid_external_plugin_id(std::string_view id) {
  if (id.size() != 9)
    return false;
  for (char c : id) {
    const auto uc = static_cast<unsigned char>(c);
    const bool letter = (uc >= 'A' && uc <= 'Z') || (uc >= 'a' && uc <= 'z');
    const bool digit = uc >= '0' && uc <= '9';
    if (!letter && !digit)
      return false;
  }
  return true;
}

inline bool valid_sprx_config_id(std::string_view id) {
  if (id.empty() || id.size() >= 32)
    return false;
  for (char c : id) {
    const auto uc = static_cast<unsigned char>(c);
    const bool letter = (uc >= 'A' && uc <= 'Z') || (uc >= 'a' && uc <= 'z');
    const bool digit = uc >= '0' && uc <= '9';
    if (!letter && !digit && uc != '_' && uc != '-' && uc != '.')
      return false;
  }
  return true;
}

inline bool valid_overlay_metric_id(std::string_view id) {
  return id == "fps" || id == "cpu" || id == "gpu" || id == "memory" ||
         id == "ip" || id == "fan";
}

inline bool valid_payload_config_id(std::string_view id) {
  if (id.size() != 17 || id[0] != 'p')
    return false;
  for (char c : id.substr(1)) {
    const bool digit = c >= '0' && c <= '9';
    const bool lower_hex = c >= 'a' && c <= 'f';
    if (!digit && !lower_hex)
      return false;
  }
  return true;
}

inline bool parse_prefixed_xml(std::string_view relative, std::string_view prefix,
                               std::string *out_id) {
  constexpr std::string_view kXml = ".xml";
  if (!relative.starts_with(prefix) || !relative.ends_with(kXml))
    return false;
  const std::string_view id = relative.substr(
      prefix.size(), relative.size() - prefix.size() - kXml.size());
  if (id.empty())
    return false;
  if (out_id)
    *out_id = std::string(id);
  return true;
}

inline bool parse_id_resource(std::string_view resource,
                              std::string_view prefix,
                              bool (*valid)(std::string_view),
                              std::string *out_id) {
  std::string_view relative;
  if (!settings_plugins_relative(resource, &relative))
    return false;
  std::string id;
  if (!parse_prefixed_xml(relative, prefix, &id) || !valid(id))
    return false;
  if (out_id)
    *out_id = std::move(id);
  return true;
}

inline bool parse_external_plugin_config_resource(std::string_view resource,
                                                  std::string *out_id) {
  return parse_id_resource(resource, kExternalPluginXmlPrefix,
                           valid_external_plugin_id, out_id);
}

inline bool parse_sprx_config_resource(std::string_view resource,
                                       std::string *out_id) {
  return parse_id_resource(resource, kSprxConfigXmlPrefix,
                           valid_sprx_config_id, out_id);
}

inline bool parse_payload_config_resource(std::string_view resource,
                                          std::string *out_id) {
  return parse_id_resource(resource, kPayloadConfigXmlPrefix,
                           valid_payload_config_id, out_id);
}

inline std::string external_plugin_config_xml(std::string_view plugin_id) {
  return std::string(kExternalPluginXmlPrefix) + std::string(plugin_id) + ".xml";
}

inline std::string sprx_config_xml(std::string_view id) {
  return std::string(kSprxConfigXmlPrefix) + std::string(id) + ".xml";
}

inline std::string payload_config_xml(std::string_view id) {
  return std::string(kPayloadConfigXmlPrefix) + std::string(id) + ".xml";
}

inline bool parse_overlay_metric_resource(std::string_view resource,
                                          std::string *out_id) {
  return parse_id_resource(resource, kOverlayMetricXmlPrefix,
                           valid_overlay_metric_id, out_id);
}

inline std::string overlay_metric_xml(std::string_view id) {
  return std::string(kOverlayMetricXmlPrefix) + std::string(id) + ".xml";
}

}
