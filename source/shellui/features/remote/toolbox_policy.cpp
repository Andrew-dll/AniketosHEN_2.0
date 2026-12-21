#include "remote/toolbox_policy.hpp"

#include "toolbox_route.hpp"

#include <cstddef>
#include <initializer_list>
#include <utility>

namespace remote_toolbox {
namespace {

bool in(std::string_view id, std::initializer_list<std::string_view> list) {
  for (std::string_view entry : list)
    if (id == entry)
      return true;
  return false;
}

bool any_prefix(std::string_view id,
                std::initializer_list<std::string_view> list) {
  for (std::string_view entry : list)
    if (id.starts_with(entry))
      return true;
  return false;
}

std::string_view kbm_field(std::string_view id) {
  return id.substr(id.rfind('-') + 1);
}

bool kbm_console_only(std::string_view id) {
  return id.starts_with("id_kbm-") &&
         in(kbm_field(id), {"input", "suspend"});
}

bool kbm_confirm_only(std::string_view id) {
  return id.starts_with("id_kbm-") &&
         in(kbm_field(id), {"reset", "clear", "delete", "delbind", "dellayer",
                            "delout", "delmacro", "delstep"});
}

std::string unescape(std::string_view text) {
  static constexpr std::pair<std::string_view, char> kEntities[] = {
      {"&amp;", '&'}, {"&lt;", '<'}, {"&gt;", '>'}, {"&quot;", '"'},
      {"&apos;", '\''}};
  std::string out;
  for (size_t at = 0; at < text.size();) {
    bool matched = false;
    if (text[at] == '&') {
      for (const auto &[name, character] : kEntities) {
        if (text.substr(at, name.size()) == name) {
          out += character;
          at += name.size();
          matched = true;
          break;
        }
      }
    }
    if (!matched)
      out += text[at++];
  }
  return out;
}

bool is_space(char c) {
  return c == ' ' || c == '\n' || c == '\t' || c == '\r';
}

}

RowClass classify(std::string_view id) {
  if (id == "id_connect_trust_all")
    return RowClass::ConsoleOnly;
  if (in(id, {"id_connect_server", "id_connect_port", "id_connect_hostname",
              "id_connect_pin"}))
    return RowClass::Disconnects;
  if (in(id, {"id_download_cheats", "id_update_check", "id_update_download",
              "id_pldc_install", "id_pldc_add_source",
              "id_pldc_search", "id_pldc_clear_filter", "id_pldc_post_done",
              "id_pldc_post_installed", "id_pin_unlock", "id_pin_set",
              "id_pin_remove", "id_np_env"}) ||
      any_prefix(id, {"id_external_plugin_run_", "id_payload_update_",
                      "id_pldc_add_pick_", "id_pldc_move_", "id_pldc_pick_"}) ||
      kbm_console_only(id))
    return RowClass::ConsoleOnly;
  if (in(id, {"id_x5guard_diag_write", "id_x5guard_diag_send",
              "id_x5guard_dump_delete", "id_x5guard_dump_now",
              "id_x5guard_dump_send", "id_plugin_delete_kstuff",
              "id_activate_account", "id_save_rp_info", "id_update_reboot",
              "id_update_delete", "id_pldc_refresh", "id_pldc_refresh_list",
              "id_pldc_clear_cache", "id_pldc_remove", "id_pldc_post_autostart",
              "id_remote_play", "id_start_opt", "id_discord_hidden",
              "id_connect_devices_revoke_all"}) ||
      any_prefix(id, {"id_external_plugin_delete_", "id_payload_remove_",
                      "id_pldc_remove_source_", "id_find_me_",
                      "id_bt_audio_forget_", "id_connect_device_revoke_"}) ||
      kbm_confirm_only(id))
    return RowClass::Confirm;
  if (in(id, {"id_plugin_kstuff_autoload", "id_pldc_master",
              "id_app_jailbreak_enabled", "id_debug_jb",
              "id_disp_titleids"}) ||
      any_prefix(id, {"id_payload_run_", "id_external_sprx_",
                      "id_external_plugin_autostart_", kPluginUiPrefix}))
    return RowClass::Trusted;
  return RowClass::Plain;
}

std::vector<Row> rows(std::string_view xml) {
  std::vector<Row> out;
  size_t at = xml.find('<');
  while (at != std::string_view::npos) {
    const size_t start = at + 1;
    if (start >= xml.size())
      break;
    const char lead = xml[start];
    if (lead == '/') {
      at = xml.find('<', start + 1);
      continue;
    }
    if (lead == '?') {
      const size_t end = xml.find("?>", start + 1);
      at = end == std::string_view::npos ? end : xml.find('<', end + 2);
      continue;
    }
    if (lead == '!') {
      if (xml.substr(start, 3) == "!--") {
        const size_t end = xml.find("-->", start + 3);
        at = end == std::string_view::npos ? end : xml.find('<', end + 3);
      } else if (xml.substr(start, 8) == "![CDATA[") {
        const size_t end = xml.find("]]>", start + 8);
        at = end == std::string_view::npos ? end : xml.find('<', end + 3);
      } else {
        const size_t end = xml.find('>', start + 1);
        at = end == std::string_view::npos ? end : xml.find('<', end + 1);
      }
      continue;
    }
    size_t name_end = start;
    while (name_end < xml.size() && !is_space(xml[name_end]) &&
           xml[name_end] != '/' && xml[name_end] != '>')
      ++name_end;
    Row row;
    row.kind = std::string(xml.substr(start, name_end - start));
    size_t pos = name_end;
    while (pos < xml.size() && xml[pos] != '>') {
      while (pos < xml.size() && (is_space(xml[pos]) || xml[pos] == '/'))
        ++pos;
      if (pos >= xml.size() || xml[pos] == '>')
        break;
      if (xml[pos] == '<')
        return out;
      const size_t key_start = pos;
      while (pos < xml.size() && !is_space(xml[pos]) && xml[pos] != '=' &&
             xml[pos] != '>' && xml[pos] != '/' && xml[pos] != '<')
        ++pos;
      const std::string_view key = xml.substr(key_start, pos - key_start);
      while (pos < xml.size() && is_space(xml[pos]))
        ++pos;
      if (pos >= xml.size() || xml[pos] != '=' || key.empty())
        return out;
      ++pos;
      while (pos < xml.size() && is_space(xml[pos]))
        ++pos;
      if (pos >= xml.size() || (xml[pos] != '"' && xml[pos] != '\''))
        return out;
      const char quote = xml[pos++];
      const size_t close = xml.find(quote, pos);
      const size_t boundary = xml.find('<', pos);
      if (close == std::string_view::npos ||
          (boundary != std::string_view::npos && boundary < close))
        return out;
      const std::string_view value = xml.substr(pos, close - pos);
      if (key == "id")
        row.id = unescape(value);
      else if (key == "title")
        row.title = unescape(value);
      pos = close + 1;
    }
    if (pos >= xml.size())
      return out;
    at = xml.find('<', pos);
    if (!row.id.empty())
      out.push_back(std::move(row));
  }
  return out;
}

bool actionable(std::string_view kind) {
  return kind == "toggle_switch" || kind == "list" || kind == "text_field" ||
         kind == "button" || kind == "option";
}

std::string resource_for(std::string_view requested, std::string_view root) {
  if (requested.empty() || requested == "root")
    return std::string(root);
  const bool prefixed =
      toolbox::settings_plugins_relative(requested, nullptr);
  const std::string_view relative =
      prefixed ? requested.substr(toolbox::kSettingsPluginsPrefix.size())
               : requested;
  if (relative.empty() || relative.find('/') != std::string_view::npos ||
      relative.find('\\') != std::string_view::npos ||
      relative.find("..") != std::string_view::npos ||
      relative.size() <= 4 || !relative.ends_with(".xml"))
    return {};
  if (prefixed)
    return std::string(requested);
  return std::string(toolbox::kSettingsPluginsPrefix) + std::string(requested);
}

}
