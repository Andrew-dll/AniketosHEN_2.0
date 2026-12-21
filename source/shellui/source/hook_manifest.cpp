/* Copyright (C) 2025 OnionHEN / LightningMods */

#include "hooked_funcs.hpp"
#include "external_symbols.hpp"
#include "plugins_registry.hpp"
#include "shellui_state.hpp"
#include "onpress_policy.hpp"
#include "progress_dialog.hpp"
#include "plugin_progress.hpp"
#include "payload_center.hpp"
#include "payload_progress.hpp"
#include "remote_play.hpp"
#include "connect_page.hpp"
#include "toolbox_route.hpp"
#include "toolbox_dispatch.hpp"
#include "update_pages.hpp"
#include "update_progress.hpp"
#include "dynamic_ui_runtime.hpp"
#include "external_plugin_ui.hpp"
#include "external_sprx_ui.hpp"
#include "aniketos_shell/toolbox/kbm_toolbox.hpp"
#include "aniketos_shell/toolbox/bt_audio_page.hpp"
#include "aniketos_shell/folders/folders.hpp"
#include "aniketos_shell/system_ui/pin_lock.hpp"
#include "x5guard/diag.hpp"
#include <string>

extern MonoObject* MemoryStream_Instance;

void generate_plugins_xml(std::string& xml_buffer);
void generate_sprx_xml(std::string& xml_buffer);
void generate_plugin_config_xml(std::string& xml_buffer);

static MonoDomain* current_mono_domain() {
  MonoDomain* domain = mono_domain_get ? mono_domain_get() : nullptr;
  return domain ? domain : Root_Domain;
}

bool toolbox_render_page(const toolbox::RouteResult& route,
                         const std::string& resource, bool cheats_shortcut,
                         bool cheats_shortcut_not_open, std::string& xml) {
  switch (route.page) {
  case toolbox::Page::DebugSettings:
    if (!Folders::ServePendingRootXml(xml))
      generate_toolbox_xml(xml);
    break;
  case toolbox::Page::PayloadCenter:
    aniketos::shellui::payload_center::generate_center_xml(xml);
    break;
  case toolbox::Page::Payloads:
    aniketos::shellui::payload_center::generate_installed_xml(xml);
    break;
  case toolbox::Page::PayloadConfig: {
    std::string payload_id;
    toolbox::parse_payload_config_resource(resource, &payload_id);
    generate_payload_config_xml(xml, payload_id);
    break;
  }
  case toolbox::Page::OverlayMetrics:
    generate_overlay_metrics_xml(xml);
    break;
  case toolbox::Page::OverlayMetricConfig: {
    std::string metric_id;
    toolbox::parse_overlay_metric_resource(resource, &metric_id);
    generate_overlay_metric_xml(xml, metric_id);
    break;
  }
  case toolbox::Page::Plugins:
    generate_plugins_xml(xml);
    break;
  case toolbox::Page::Sprx:
    generate_sprx_xml(xml);
    break;
  case toolbox::Page::SprxConfig: {
    std::string sprx_id;
    toolbox::parse_sprx_config_resource(resource, &sprx_id);
    aniketos::shellui::external_sprx::generate_config_xml(xml, sprx_id);
    break;
  }
  case toolbox::Page::PluginConfig: {
    std::string plugin_id;
    if (toolbox::parse_external_plugin_config_resource(resource, &plugin_id)) {
      g_ui.active_plugin = plugin_id;
      aniketos::shellui::external_plugins::generate_config_xml(xml, plugin_id);
      break;
    }
    const aniketos::plugins::Descriptor* descriptor =
        aniketos::plugins::find_by_config_xml_resource(resource);
    g_ui.active_plugin =
        descriptor ? std::string(descriptor->key)
                   : std::string(aniketos::plugins::default_key());
    generate_plugin_config_xml(xml);
    break;
  }
  case toolbox::Page::Cheats:
    generate_cheats_xml(xml, g_ui.current_menu_tid, cheats_shortcut,
                        cheats_shortcut_not_open);
    if (route.clear_cheat_shortcuts_after)
      g_ui.clear_cheat_shortcuts();
    break;
  case toolbox::Page::AutoPayloads:
    generate_payload_xml(xml);
    break;
  case toolbox::Page::Account:
    generate_account_xml(xml);
    break;
  case toolbox::Page::CheatProgress:
    generate_cheat_progress_xml(xml);
    break;
  case toolbox::Page::PluginProgress:
    generate_plugin_progress_xml(xml);
    break;
  case toolbox::Page::PayloadAutostart:
    aniketos::shellui::payload_center::generate_autostart_xml(xml);
    break;
  case toolbox::Page::PayloadAdd:
    aniketos::shellui::payload_center::generate_add_payload_xml(xml);
    break;
  case toolbox::Page::PayloadBrowse:
    aniketos::shellui::payload_center::generate_browse_xml(xml);
    break;
  case toolbox::Page::PayloadDetail:
    aniketos::shellui::payload_center::generate_detail_xml(xml);
    break;
  case toolbox::Page::PayloadSettings:
    aniketos::shellui::payload_center::generate_settings_xml(xml);
    break;
  case toolbox::Page::PayloadIncluded:
    aniketos::shellui::payload_center::generate_included_xml(xml);
    break;
  case toolbox::Page::PayloadPostInstall:
    aniketos::shellui::payload_center::generate_post_install_xml(xml);
    break;
  case toolbox::Page::PayloadProgress:
    generate_payload_progress_xml(xml);
    break;
  case toolbox::Page::HenUpdate:
    generate_hen_update_xml(xml);
    break;
  case toolbox::Page::HenUpdateOptions:
    generate_hen_update_options_xml(xml);
    break;
  case toolbox::Page::HenUpdateReleases:
    generate_hen_update_releases_xml(xml);
    break;
  case toolbox::Page::HenUpdateProgress:
    generate_hen_update_progress_xml(xml);
    break;
  case toolbox::Page::Kbm:
    kbm_toolbox::generate_xml(xml, resource);
    break;
  case toolbox::Page::RemotePlay:
    generate_remote_play_xml(xml);
    break;
  case toolbox::Page::Connect:
    generate_connect_xml(xml);
    break;
  case toolbox::Page::BtAudio:
    BtAudioPage::GenerateXml(xml);
    break;
  case toolbox::Page::FolderSort:
    xml = Folders::FolderSortResourceXml(resource);
    break;
  default:
    return false;
  }
  return true;
}

uint64_t GetManifestResourceStream_Hook(uint64_t inst, MonoString* file_name) {
  if (!shellui_hooks_are_ready())
    return GetManifestResourceStream_Original
               ? GetManifestResourceStream_Original(inst, file_name)
               : 0;

  std::string xml;
  const std::string resource_name = Mono_to_String(file_name);
  MonoDomain* domain = current_mono_domain();
  const bool dynamic_page =
      aniketos::shellui::dynamic_ui::render_resource(resource_name, xml);

  const bool shortcut = g_ui.any_cheat_shortcut();
  const bool shortcut_not_open = g_ui.cheats_shortcut_activated_not_open;

  toolbox::RouteResult route{};
  if (dynamic_page) {
    g_ui.set_active_page(toolbox::Page::DynamicPlugin);
  } else {
    route = toolbox::resolve_resource({
        .resource = resource_name,
        .names =
            {
                .payloads_xml = payloads_xml,
                .debug_settings_xml = debug_settings_xml,
                .cheats_xml = cheats_xml,
            },
        .cheats_shortcut = g_ui.cheats_shortcut_activated,
        .cheats_shortcut_not_open = g_ui.cheats_shortcut_activated_not_open,
    });

    g_ui.set_active_page(toolbox::active_page_after_resource(
        g_ui.active_page, route.page, resource_name));
  }

  const bool pin_locked = PinLock::Blocks(route.page, dynamic_page);
  if (route.page == toolbox::Page::RedirectOgDebug && !pin_locked) {
    MonoString* debug_resource =
        (domain && mono_string_new)
            ? mono_string_new(domain, debug_settings_xml.c_str())
            : file_name;
    return GetManifestResourceStream_Original(inst, debug_resource);
  }

  if (!dynamic_page && (route.page == toolbox::Page::None ||
                        route.page == toolbox::Page::SuperuserPass)) {
    return GetManifestResourceStream_Original(inst, file_name);
  }

  if (!MemoryStream_IO) {
    if (!domain)
      return GetManifestResourceStream_Original(inst, file_name);
    MonoAssembly* assembly = mono_domain_assembly_open(
        domain, "/system_ex/common_ex/lib/mscorlib.dll");
    if (!assembly)
      return GetManifestResourceStream_Original(inst, file_name);
    MonoImage* mscorlib_image = mono_assembly_get_image(assembly);
    if (!mscorlib_image)
      return GetManifestResourceStream_Original(inst, file_name);

    MemoryStream_IO =
        mono_class_from_name(mscorlib_image, "System.IO", "MemoryStream");
    X5Guard::Diag::Note(X5Guard::Diag::Kind::Class, "System.IO.MemoryStream",
                        MemoryStream_IO != nullptr, "mscorlib", "Toolbox");
    if (!MemoryStream_IO)
      return GetManifestResourceStream_Original(inst, file_name);
  }

  if (pin_locked) {
    xml = PinLock::LockedPageXml(resource_name);
  } else if (!dynamic_page) {
    if (route.page == toolbox::Page::DebugSettings)
      LoadSettings();
    if (!toolbox_render_page(route, resource_name, shortcut, shortcut_not_open,
                             xml))
      return GetManifestResourceStream_Original(inst, file_name);
  }

  MemoryStream_Instance = New_Mono_XML_From_String(xml, domain);
  if (!MemoryStream_Instance)
    return GetManifestResourceStream_Original(inst, file_name);

  return reinterpret_cast<uint64_t>(MemoryStream_Instance);
}
