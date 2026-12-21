#include "remote/toolbox_remote.hpp"

#include "remote/registry.hpp"
#include "remote/toolbox_policy.hpp"

#include "aniketos_shell/system_ui/pin_lock.hpp"
#include "dynamic_ui_runtime.hpp"
#include "hooked_funcs.hpp"
#include "ipc.hpp"
#include "onion_cjson.hpp"
#include "settings_page_refresh.hpp"
#include "shellui_state.hpp"
#include "toolbox_dispatch.hpp"
#include "toolbox_navigation.hpp"

#include <cstdlib>
#include <pthread.h>
#include <string>
#include <unistd.h>
#include <utility>
#include <vector>

namespace {

namespace dynamic_ui = aniketos::shellui::dynamic_ui;
using remote_toolbox::RowClass;

struct Press {
  bool active = false;
  std::string open;
  int back = 0;
};
Press press;

struct KeepActivePage {
  toolbox::Page page = g_ui.active_page;
  std::string plugin = g_ui.active_plugin;
  ~KeepActivePage() {
    g_ui.active_page = page;
    g_ui.active_plugin = plugin;
  }
};

toolbox::RouteResult route_of(const std::string &resource) {
  return toolbox::resolve_resource({
      .resource = resource,
      .names = {.payloads_xml = payloads_xml,
                .debug_settings_xml = debug_settings_xml,
                .cheats_xml = cheats_xml},
  });
}

bool needs_approval(toolbox::Page page) {
  return page == toolbox::Page::Account || page == toolbox::Page::RemotePlay;
}

bool render(const std::string &resource, bool approved, std::string &xml,
            std::string &error) {
  if (dynamic_ui::render_resource_detached(resource, xml)) {
    if (!PinLock::Blocks(toolbox::Page::DynamicPlugin, true))
      return true;
    error = "pin_locked";
    return false;
  }
  const toolbox::RouteResult route = route_of(resource);
  if (route.page == toolbox::Page::None ||
      route.page == toolbox::Page::SuperuserPass ||
      route.page == toolbox::Page::RedirectOgDebug) {
    error = "console_only";
    return false;
  }
  if (needs_approval(route.page) && !approved) {
    error = "approval_required";
    return false;
  }
  if (PinLock::Blocks(route.page, false)) {
    error = "pin_locked";
    return false;
  }
  KeepActivePage keep;
  g_ui.active_page = route.page;
  if (!toolbox_render_page(route, resource, false, false, xml)) {
    error = "console_only";
    return false;
  }
  return true;
}

cJSON *page_json(const std::string &requested, const std::string &xml) {
  cJSON *out = cJSON_CreateObject();
  cJSON_AddStringToObject(out, "resource", requested.c_str());
  cJSON_AddStringToObject(out, "xml", xml.c_str());
  cJSON *unsafe = cJSON_AddArrayToObject(out, "unsafe");
  cJSON *confirm = cJSON_AddArrayToObject(out, "confirm");
  cJSON *disconnects = cJSON_AddArrayToObject(out, "disconnects");
  cJSON *trusted = cJSON_AddArrayToObject(out, "trusted");
  for (const remote_toolbox::Row &row : remote_toolbox::rows(xml)) {
    if (!remote_toolbox::actionable(row.kind))
      continue;
    cJSON *list = nullptr;
    switch (remote_toolbox::classify(row.id)) {
    case RowClass::ConsoleOnly: list = unsafe; break;
    case RowClass::Confirm: list = confirm; break;
    case RowClass::Disconnects: list = disconnects; break;
    case RowClass::Trusted: list = trusted; break;
    case RowClass::Plain: break;
    }
    if (list)
      cJSON_AddItemToArray(list, cJSON_CreateString(row.id.c_str()));
  }
  return out;
}

bool bool_arg(const cJSON *args, const char *name) {
  return cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(args, name));
}

void *reload_util_later(void *) {
  usleep(500 * 1000);
  IPC_Client::getInstance(true).Reload_Daemon_Settings();
  return nullptr;
}

void commit_after_reply(bool reload_main) {
  settings_commit(reload_main, false);
  pthread_t thread;
  if (pthread_create(&thread, nullptr, reload_util_later, nullptr) == 0)
    pthread_detach(thread);
  else
    IPC_Client::getInstance(true).Reload_Daemon_Settings();
}

void emit_changed(const std::string &requested) {
  cJSON *event = cJSON_CreateObject();
  cJSON_AddStringToObject(event, "domain", "toolbox");
  cJSON_AddStringToObject(event, "resource", requested.c_str());
  remote_emit("changed", onion_cjson::print_owned(event));
}

bool op_page(const std::string &args_json, std::string &result,
             std::string &error) {
  onion_cjson::Root args(args_json);
  if (!args || !cJSON_IsObject(args.get())) {
    error = "bad_request";
    return false;
  }
  const std::string requested =
      onion_cjson::scalar_item(args.get(), "resource");
  const std::string resource =
      remote_toolbox::resource_for(requested, debug_settings_xml);
  if (resource.empty()) {
    error = "bad_request";
    return false;
  }
  std::string xml;
  if (!render(resource, bool_arg(args.get(), "approved"), xml, error))
    return false;
  result = onion_cjson::print_owned(page_json(requested, xml));
  return true;
}

bool op_press(const std::string &args_json, std::string &result,
              std::string &error) {
  onion_cjson::Root args(args_json);
  if (!args || !cJSON_IsObject(args.get())) {
    error = "bad_request";
    return false;
  }
  press = {};
  const std::string requested =
      onion_cjson::scalar_item(args.get(), "resource");
  const std::string resource =
      remote_toolbox::resource_for(requested, debug_settings_xml);
  const std::string id = onion_cjson::scalar_item(args.get(), "id");
  const std::string value = onion_cjson::scalar_item(args.get(), "value");
  if (resource.empty() || id.empty() || value.size() > 4096) {
    error = "bad_request";
    return false;
  }
  const bool approved = bool_arg(args.get(), "approved");
  std::string xml;
  if (!render(resource, approved, xml, error))
    return false;
  const remote_toolbox::Row *row = nullptr;
  const std::vector<remote_toolbox::Row> page_rows =
      remote_toolbox::rows(xml);
  for (const remote_toolbox::Row &candidate : page_rows) {
    if (candidate.id == id) {
      row = &candidate;
      break;
    }
  }
  if (!row) {
    error = "not_found";
    return false;
  }
  if (!remote_toolbox::actionable(row->kind)) {
    error = "not_actionable";
    return false;
  }
  const RowClass row_class = remote_toolbox::classify(id);
  if (row_class == RowClass::ConsoleOnly) {
    error = "console_only";
    return false;
  }
  if (row_class != RowClass::Plain && !bool_arg(args.get(), "trusted")) {
    error = "approval_required";
    return false;
  }
  if (id.starts_with(remote_toolbox::kPluginUiPrefix)) {
    if (dynamic_ui::dispatch_control_on(resource, id, value) !=
        dynamic_ui::DispatchResult::Accepted) {
      error = "unavailable";
      return false;
    }
  } else if (toolbox_remote_press(resource, id, value, row->title) ==
             OnPressResult::NotMine) {
    error = "console_only";
    return false;
  }
  emit_changed(requested);
  const Press moved = std::move(press);
  press = {};
  if (moved.back > 0) {
    cJSON *out = cJSON_CreateObject();
    cJSON_AddStringToObject(out, "resource", requested.c_str());
    cJSON_AddNumberToObject(out, "back", moved.back);
    result = onion_cjson::print_owned(out);
    return true;
  }
  xml.clear();
  if (!render(resource, approved, xml, error))
    return false;
  cJSON *out = page_json(requested, xml);
  if (!moved.open.empty())
    cJSON_AddStringToObject(out, "open", moved.open.c_str());
  result = onion_cjson::print_owned(out);
  return true;
}

}

bool toolbox_remote_pressing() { return press.active; }

void toolbox_remote_open(const std::string &file) { press.open = file; }

void toolbox_remote_back(int pages) { press.back = pages; }

OnPressResult toolbox_remote_press(const std::string &resource,
                                   const std::string &id,
                                   const std::string &value,
                                   const std::string &title) {
  press = {};
  if (id == "id_disp_titleids") {
    const bool on = std::atol(value.c_str()) != 0;
    if (on == g_settings.display_tids)
      return OnPressResult::EarlyReturn;
    g_settings.display_tids = on;
    settings_commit(false, false);
    shellui_request_home_reload();
    return OnPressResult::Handled;
  }
  const toolbox::RouteResult route = route_of(resource);
  OnPressResult result;
  OnPressContext ctx;
  {
    KeepActivePage keep;
    g_ui.active_page = route.page;
    ctx.id = id;
    ctx.value = value;
    ctx.title = title;
    press.active = true;
    result = dispatch_toolbox_press(
        toolbox::onpress_domain_for_page(route.page), ctx);
    press.active = false;
  }
  if ((result == OnPressResult::Handled ||
       result == OnPressResult::Consumed) &&
      ctx.dirty) {
    if (remote_toolbox::classify(id) == RowClass::Disconnects)
      commit_after_reply(ctx.reload_main);
    else
      settings_commit(ctx.reload_main, ctx.reload_util);
  }
  if (result != OnPressResult::NotMine && !toolbox_is_stack_under_transition())
    aniketos::shellui::settings::refresh_shown();
  return result;
}

void toolbox_remote_register() {
  remote_register("toolbox.page", op_page, true);
  remote_register("toolbox.press", op_press, true);
}
