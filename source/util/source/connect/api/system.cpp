#include "api_common.hpp"
#include "connect/api.hpp"
#include "connect/bridge.hpp"

#include <aniketos/ipc_client.hpp>

#include <cstring>
#include <string>

namespace web::api {
namespace {

constexpr const char *kActions[] = {"reboot", "shutdown", "rest", "restart_ui"};

bool valid_action(const char *action) {
  for (const char *candidate : kActions) {
    if (std::strcmp(candidate, action) == 0)
      return true;
  }
  return false;
}

void power(Request &req, Response &res) {
  Json body = json_body(req, res);
  if (!body)
    return;

  const char *action = onion_cjson::string_item(body.get(), "action", "");
  if (!valid_action(action)) {
    fail(res, 400, "invalid_action", "action is reboot, shutdown, rest or restart_ui.");
    return;
  }
  if (!cJSON_IsTrue(onion_cjson::item(body.get(), "confirm"))) {
    fail(res, 400, "confirm_required", "Send \"confirm\": true.");
    return;
  }

  cJSON *args = cJSON_CreateObject();
  cJSON_AddStringToObject(args, "action", action);
  std::string reply;
  if (!bridge_call("system.power", onion_cjson::print_owned(args), reply, 5000)) {
    const bool ui_down = reply == "shellui_unavailable" || reply == "shellui_timeout";
    if (!ui_down || std::strcmp(action, "restart_ui") != 0 ||
        !IPC_Client::getInstance(false).RestartShellUI()) {
      bridge_fail(res, reply);
      return;
    }
  }

  cJSON *data = cJSON_CreateObject();
  cJSON_AddStringToObject(data, "action", action);
  ok(res, data, 202);
}

}

void register_system() {
  route(Method::Post, "/api/v1/system/power", Authed | Mutating | Dangerous, power);
}

}
