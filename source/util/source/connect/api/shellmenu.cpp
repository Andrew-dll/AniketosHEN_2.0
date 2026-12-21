#include "api_common.hpp"
#include "connect/api.hpp"

#include <cstring>
#include <string>

namespace web::api {

void decorate_media_rows(cJSON *page);
void register_shellmenu_media();

namespace {

constexpr int kBridgeTimeoutMs = 10000;

cJSON *build_op_args(const Request &req, const std::string &page) {
  cJSON *args = cJSON_CreateObject();
  cJSON_AddStringToObject(args, "page", page.c_str());
  cJSON_AddBoolToObject(args, "trusted", trusted(req));
  return args;
}

void answer_page(Response &res, const char *op, cJSON *args) {
  cJSON *page = nullptr;
  if (!bridge_json(res, op, args, kBridgeTimeoutMs, &page))
    return;
  decorate_media_rows(page);
  ok(res, page);
}

void get_page(Request &req, Response &res) {
  std::string page;
  if (!text_param(req, res, "page", &page))
    return;
  answer_page(res, "shellmenu.page", build_op_args(req, page));
}

void apply_row(Request &req, Response &res) {
  std::string page;
  std::string row;
  if (!text_param(req, res, "page", &page) || !text_param(req, res, "row", &row))
    return;
  Json body = json_body(req, res);
  if (!body)
    return;
  const cJSON *value = onion_cjson::item(body.get(), "value");
  const cJSON *action = onion_cjson::item(body.get(), "action");
  const bool valid_value =
      value && !action &&
      (cJSON_IsBool(value) || cJSON_IsNumber(value) ||
       (cJSON_IsString(value) && value->valuestring &&
        std::strlen(value->valuestring) <= 1024));
  const bool valid_action = cJSON_IsTrue(action) && !value;
  if (!valid_value && !valid_action) {
    fail(res, 400, "invalid_value", "Send {\"value\": ...} or {\"action\": true}.");
    return;
  }
  cJSON *args = build_op_args(req, page);
  cJSON_AddStringToObject(args, "row", row.c_str());
  if (value)
    cJSON_AddItemToObject(args, "value", cJSON_Duplicate(value, true));
  else
    cJSON_AddTrueToObject(args, "action");
  answer_page(res, "shellmenu.apply", args);
}

}

void register_shellmenu() {
  route(Method::Get, "/api/v1/shellmenu/pages/{page}", Authed, get_page);
  route(Method::Post, "/api/v1/shellmenu/pages/{page}/rows/{row}", Authed | Mutating,
        apply_row);
  register_shellmenu_media();
}

}
