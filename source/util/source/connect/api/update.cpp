#include "api_common.hpp"
#include "connect/api.hpp"
#include "update/update_service.hpp"

#include <cstdint>

namespace web::api {
namespace {

using aniketos::update::Service;

constexpr const char *kChannel = "stable";

const char *state_name(aniketos::update::Status::State state) {
  switch (state) {
  case aniketos::update::Status::State::Running:
    return "running";
  case aniketos::update::Status::State::Ok:
    return "ok";
  case aniketos::update::Status::State::Error:
    return "error";
  default:
    return "idle";
  }
}

void respond_started(Response &res, Service::StartResult result) {
  switch (result) {
  case Service::StartResult::Started:
    ok(res, update_json(Service::instance().status()), 202);
    return;
  case Service::StartResult::AlreadyRunning:
    fail(res, 409, "busy", "An update job is already running.");
    return;
  case Service::StartResult::Rejected:
    fail(res, 422, "failed", "The update service refused.");
    return;
  }
}

}

cJSON *update_json(const aniketos::update::Status &s) {
  cJSON *out = cJSON_CreateObject();
  cJSON_AddNumberToObject(out, "task_id", s.task_id);
  cJSON_AddStringToObject(out, "state", state_name(s.state));
  cJSON_AddStringToObject(out, "phase", s.phase.c_str());
  cJSON_AddNumberToObject(out, "progress", s.progress);
  cJSON_AddStringToObject(out, "error", s.error.c_str());
  cJSON_AddStringToObject(out, "installed", s.installed.c_str());
  cJSON_AddStringToObject(out, "version", s.version.c_str());
  cJSON_AddStringToObject(out, "summary", s.summary.c_str());
  cJSON_AddStringToObject(out, "channel", s.channel.c_str());
  cJSON_AddNumberToObject(out, "size", static_cast<double>(s.size));
  cJSON_AddNumberToObject(out, "checked_at", static_cast<double>(s.checked_at));
  cJSON_AddBoolToObject(out, "newer", s.newer);
  cJSON_AddBoolToObject(out, "downloaded", s.downloaded);
  return out;
}

void register_update() {
  route(Method::Get, "/api/v1/update", Authed, [](Request &, Response &res) {
    ok(res, update_json(Service::instance().status()));
  });
  route(Method::Post, "/api/v1/update/check", Authed | Mutating,
        [](Request &, Response &res) {
          respond_started(res, Service::instance().check(kChannel, false));
        });
  route(Method::Post, "/api/v1/update/download", Authed | Mutating | Dangerous,
        [](Request &, Response &res) {
          respond_started(res, Service::instance().download(kChannel));
        });
  route(Method::Delete, "/api/v1/update/tasks/{id}", Authed | Mutating,
        [](Request &req, Response &res) {
          uint32_t id = 0;
          if (!task_param(req, res, Service::instance().status().task_id, &id))
            return;
          if (!Service::instance().cancel(id)) {
            fail(res, 409, "not_running", "This task is not running.");
            return;
          }
          ok(res, update_json(Service::instance().status()));
        });
}

}
