#include "remote_internal.hpp"

#include "onion_cjson.hpp"
#include "remote_apps.hpp"

#include <aniketos/lnc.h>
#include <aniketos/proc_query.h>

#include <string>

extern int (*sceSystemServiceGetAppIdOfRunningBigApp)(void);
extern int (*sceSystemServiceGetAppTitleId)(int app_id, char *title_id);
bool Get_Running_App_TID(std::string &title_id, int &big_app_id);

namespace RemoteBridge::detail {
namespace {

bool running_app(std::string &title_id, int &app_id) {
  app_id = -1;
  return sceSystemServiceGetAppIdOfRunningBigApp &&
         sceSystemServiceGetAppTitleId &&
         Get_Running_App_TID(title_id, app_id);
}

std::string answer(const std::string &title_id, int app_id,
                   bool already_running) {
  cJSON *out = cJSON_CreateObject();
  if (title_id.empty())
    cJSON_AddNullToObject(out, "title_id");
  else
    cJSON_AddStringToObject(out, "title_id", title_id.c_str());
  cJSON_AddNumberToObject(out, "app_id", app_id);
  if (already_running)
    cJSON_AddTrueToObject(out, "already_running");
  return onion_cjson::print_owned(out);
}

bool title_arg(const std::string &args, std::string &id, bool optional) {
  onion_cjson::Root root(args);
  if (!root || !cJSON_IsObject(root.get()))
    return false;
  const cJSON *title = onion_cjson::item(root.get(), "title_id");
  if (!title) {
    id.clear();
    return optional;
  }
  if (!cJSON_IsString(title) || !title->valuestring)
    return false;
  id = title->valuestring;
  return (optional && id.empty()) || remote_apps::valid_title_id(id);
}

bool op_running(const std::string &, std::string &result, std::string &) {
  std::string title_id;
  int app_id = -1;
  if (!running_app(title_id, app_id))
    title_id.clear();
  result = answer(title_id, title_id.empty() ? -1 : app_id, false);
  return true;
}

bool op_launch(const std::string &args, std::string &result,
               std::string &error_code) {
  std::string id;
  if (!title_arg(args, id, false)) {
    error_code = "bad_request";
    return false;
  }
  std::string running;
  int app_id = -1;
  if (running_app(running, app_id)) {
    if (running != id) {
      error_code = "other_running";
      return false;
    }
    result = answer(id, app_id, true);
    return true;
  }
  int user = -1;
  if (sceUserServiceGetForegroundUser(&user) != 0 || user < 0) {
    error_code = "failed";
    return false;
  }
  LncAppParam param{sizeof(LncAppParam), user, 0, 0, Flag_None};
  const int ret = sceLncUtilLaunchApp(id.c_str(), nullptr, &param);
  if (ret >= 0) {
    result = answer(id, ret, false);
    return true;
  }
  switch (static_cast<uint32_t>(ret)) {
  case SCE_LNC_UTIL_ERROR_ALREADY_RUNNING:
    result = answer(id, -1, true);
    return true;
  case SCE_LNC_UTIL_ERROR_ALREADY_RUNNING_KILL_NEEDED:
  case SCE_LNC_UTIL_ERROR_ALREADY_RUNNING_SUSPEND_NEEDED:
    error_code = "other_running";
    return false;
  case SCE_LNC_ERROR_APP_NOT_FOUND:
    error_code = "not_found";
    return false;
  default:
    error_code = "failed";
    return false;
  }
}

bool op_close(const std::string &args, std::string &result,
              std::string &error_code) {
  std::string id;
  if (!title_arg(args, id, true)) {
    error_code = "bad_request";
    return false;
  }
  std::string running;
  int app_id = -1;
  if (!running_app(running, app_id) || (!id.empty() && running != id)) {
    error_code = "not_running";
    return false;
  }
  const int ret =
      static_cast<int>(sceLncUtilKillApp(static_cast<uint32_t>(app_id)));
  if (ret < 0) {
    error_code = "failed";
    return false;
  }
  result = answer(running, app_id, false);
  return true;
}

bool op_process(const std::string &, std::string &result,
                std::string &error_code) {
  std::string title_id;
  int app_id = -1;
  if (!running_app(title_id, app_id)) {
    error_code = "not_running";
    return false;
  }
  aniketos_bigapp_process_t process{};
  const int found = aniketos_resolve_running_bigapp(&process);
  if ((found != 0 && found != -2) || process.pid <= 0 ||
      process.session_generation == 0 || !process.process_name[0]) {
    error_code = "no_process";
    return false;
  }
  cJSON *out = cJSON_CreateObject();
  cJSON_AddStringToObject(out, "title_id", title_id.c_str());
  cJSON_AddNumberToObject(out, "app_id", process.appid);
  cJSON_AddNumberToObject(out, "pid", process.pid);
  cJSON_AddStringToObject(out, "process", process.process_name);
  cJSON_AddStringToObject(
      out, "generation", std::to_string(process.session_generation).c_str());
  result = onion_cjson::print_owned(out);
  return true;
}

}

void apps_register() {
  remote_register("apps.running", op_running, false);
  remote_register("apps.launch", op_launch, false);
  remote_register("apps.close", op_close, false);
  remote_register("apps.process", op_process, false);
}

}
