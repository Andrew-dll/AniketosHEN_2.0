#include "api_common.hpp"
#include "connect/api.hpp"
#include "update/launcher_service.hpp"

namespace web::api {
namespace {

using aniketos::launcher::Service;
using aniketos::launcher::Status;

const char *state_name(Status::State state) {
  switch (state) {
  case Status::State::Running:
    return "running";
  case Status::State::Ok:
    return "ok";
  case Status::State::Error:
    return "error";
  default:
    return "idle";
  }
}

void answer_started(Response &res, Service::StartResult result) {
  if (result == Service::StartResult::AlreadyRunning) {
    fail(res, 409, "busy", "A launcher job is already running.");
  } else if (result == Service::StartResult::Rejected) {
    fail(res, 422, "unsupported",
         "The launcher needs YouTube and a supported firmware.");
  } else {
    ok(res, launcher_json(Service::instance().status()), 202);
  }
}

void get_launcher(Request &, Response &res) {
  ok(res, launcher_json(Service::instance().status()));
}

void install_launcher(Request &, Response &res) {
  answer_started(res, Service::instance().install());
}

void cancel_launcher_task(Request &req, Response &res) {
  uint32_t id = 0;
  if (!task_param(req, res, Service::instance().status().task_id, &id))
    return;
  if (!Service::instance().cancel(id)) {
    fail(res, 409, "not_running", "This task is not running.");
    return;
  }
  ok(res, launcher_json(Service::instance().status()));
}

}

cJSON *launcher_json(const aniketos::launcher::Status &status) {
  cJSON *out = cJSON_CreateObject();
  cJSON_AddNumberToObject(out, "task_id", status.task_id);
  cJSON_AddStringToObject(out, "state", state_name(status.state));
  cJSON_AddStringToObject(out, "phase", status.phase.c_str());
  cJSON_AddNumberToObject(out, "progress", status.progress);
  cJSON_AddStringToObject(out, "error", status.error.c_str());
  cJSON_AddStringToObject(out, "version", status.version.c_str());
  cJSON_AddStringToObject(out, "installed", status.installed.c_str());
  cJSON_AddNumberToObject(out, "size", static_cast<double>(status.size));
  cJSON_AddBoolToObject(out, "youtube", status.youtube);
  cJSON_AddBoolToObject(out, "supported", status.supported);
  cJSON_AddBoolToObject(out, "downloaded", status.installed_flag);
  return out;
}

void register_launcher() {
  route(Method::Get, "/api/v1/launcher", Authed, get_launcher);
  route(Method::Post, "/api/v1/launcher/install", Authed | Mutating | Dangerous,
        install_launcher);
  route(Method::Delete, "/api/v1/launcher/tasks/{id}", Authed | Mutating,
        cancel_launcher_task);
}

}
