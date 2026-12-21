#include "api_common.hpp"
#include "connect/api.hpp"
#include "payload_center/payload_center_service.hpp"
#include "payload_center/payload_center_store.hpp"

#include <aniketos/payload_catalog.hpp>
#include <aniketos/payload_catalog_policy.hpp>
#include <aniketos/payload_identity.h>
#include <aniketos/payload_sources_json.hpp>

#include <cstdint>
#include <map>
#include <string>
#include <unistd.h>

namespace web::api {
namespace {

namespace catalog = aniketos::payload_catalog;
namespace center = aniketos::payload_center;

struct Installed {
  std::string identity;
  std::string version;
  std::string last_update;
  bool autostart = false;
};

const char *state_name(center::Status::State state) {
  switch (state) {
  case center::Status::State::Idle:
    return "idle";
  case center::Status::State::Running:
    return "running";
  case center::Status::State::Ok:
    return "ok";
  case center::Status::State::Error:
    return "error";
  }
  return "idle";
}

}

cJSON *task_json(const center::Status &status) {
  cJSON *task = cJSON_CreateObject();
  cJSON_AddNumberToObject(task, "task_id", status.task_id);
  cJSON_AddStringToObject(task, "state", state_name(status.state));
  cJSON_AddStringToObject(task, "phase", status.phase.c_str());
  cJSON_AddNumberToObject(task, "progress", status.progress);
  cJSON_AddNumberToObject(task, "completed",
                          static_cast<double>(status.completed));
  cJSON_AddNumberToObject(task, "total", static_cast<double>(status.total));
  cJSON_AddStringToObject(task, "error", status.error.c_str());
  cJSON_AddStringToObject(task, "item", status.item.c_str());
  cJSON_AddStringToObject(task, "identity", status.identity.c_str());
  return task;
}

namespace {

catalog::SourcesFile sources() {
  catalog::SourcesFile loaded;
  if (!catalog::load_sources_file(center::kSourcesPath, &loaded))
    loaded = catalog::default_sources();
  return loaded;
}

std::map<std::string, Installed> installed_by_key() {
  std::map<std::string, Installed> installed;
  for (const std::string &path : center::list_payload_files()) {
    center::ItemMeta meta;
    char identity[ANIKETOS_PAYLOAD_IDENTITY_SIZE] = {};
    if (!center::read_meta(path, &meta) || meta.match_key.empty() ||
        !aniketos_payload_identity_from_path(path.c_str(), identity,
                                             sizeof(identity))) {
      continue;
    }
    installed[meta.match_key] = {
        identity, meta.item_version, meta.last_update,
        access((path + ".auto_start").c_str(), F_OK) == 0};
  }
  return installed;
}

cJSON *catalog_json() {
  const auto installed = installed_by_key();
  const catalog::SourcesFile file = sources();
  cJSON *data = cJSON_CreateObject();
  cJSON *source_list = cJSON_AddArrayToObject(data, "sources");
  cJSON *items = cJSON_AddArrayToObject(data, "items");
  for (const catalog::Source &source : file.sources) {
    const std::string source_id = catalog::source_hash8(source.url);
    std::string body;
    center::CacheStatus cache;
    const bool cached =
        center::read_catalog_cache(source.url, &body, &cache);
    cJSON *source_object = cJSON_CreateObject();
    cJSON_AddStringToObject(source_object, "id", source_id.c_str());
    cJSON_AddStringToObject(source_object, "name", source.name.c_str());
    cJSON_AddStringToObject(source_object, "url", source.url.c_str());
    cJSON_AddBoolToObject(source_object, "builtin", source.builtin);
    cJSON_AddNumberToObject(
        source_object, "fetched_at",
        cached ? static_cast<double>(cache.fetched_at) : 0);
    cJSON_AddItemToArray(source_list, source_object);
    if (!cached)
      continue;
    const auto parsed = catalog::parse_catalog(body);
    if (!parsed.ok)
      continue;
    for (const catalog::Item &item : parsed.catalog.items) {
      cJSON *item_object = cJSON_CreateObject();
      cJSON_AddStringToObject(item_object, "source", source_id.c_str());
      cJSON_AddStringToObject(item_object, "id", item.id.c_str());
      cJSON_AddStringToObject(item_object, "name", item.name.c_str());
      cJSON_AddStringToObject(item_object, "version", item.version.c_str());
      cJSON_AddStringToObject(item_object, "category", item.category.c_str());
      cJSON_AddStringToObject(item_object, "description",
                              item.description.c_str());
      cJSON_AddStringToObject(item_object, "updated",
                              item.last_update.c_str());
      cJSON_AddBoolToObject(item_object, "insecure", item.insecure);
      cJSON_AddBoolToObject(item_object, "unsupported",
                            item.unsupported_binary);
      const auto found =
          installed.find(catalog::item_match_key(item, source.url));
      const bool have = found != installed.end();
      cJSON_AddBoolToObject(item_object, "installed", have);
      cJSON_AddStringToObject(
          item_object, "identity", have ? found->second.identity.c_str() : "");
      cJSON_AddStringToObject(
          item_object, "installed_version",
          have ? found->second.version.c_str() : "");
      cJSON_AddBoolToObject(item_object, "autostart",
                            have && found->second.autostart);
      cJSON_AddBoolToObject(
          item_object, "update",
          have && !item.version.empty() && !found->second.version.empty() &&
              catalog::compare_versions(item.version, item.last_update,
                                        found->second.version,
                                        found->second.last_update) > 0);
      cJSON_AddItemToArray(items, item_object);
    }
  }
  const center::Status status = center::Service::instance().status();
  if (status.task_id)
    cJSON_AddItemToObject(data, "task", task_json(status));
  else
    cJSON_AddNullToObject(data, "task");
  return data;
}

void get_catalog(Request &, Response &res) { ok(res, catalog_json()); }

void started(Response &res, center::Service::StartResult result) {
  using Result = center::Service::StartResult;
  if (result == Result::AlreadyRunning)
    fail(res, 409, "busy", "A catalog job is already running.");
  else if (result == Result::Rejected)
    fail(res, 400, "rejected", "Unknown source or item.");
  else
    ok(res, task_json(center::Service::instance().status()), 202);
}

void refresh(Request &req, Response &res) {
  std::string source_id;
  if (!req.body.empty()) {
    Json body = json_body(req, res);
    if (!body)
      return;
    source_id = onion_cjson::string_item(body.get(), "source", "");
  }
  started(res, center::Service::instance().refresh(source_id));
}

void install(Request &req, Response &res) {
  std::string source_id;
  std::string item_id;
  if (!text_param(req, res, "source", &source_id, 16) ||
      !text_param(req, res, "item", &item_id, catalog::kMaxItemName)) {
    return;
  }
  bool replace = false;
  if (!req.body.empty()) {
    Json body = json_body(req, res);
    if (!body)
      return;
    replace = onion_cjson::bool_item(body.get(), "replace");
  }
  started(res, center::Service::instance().install(source_id, item_id, replace));
}

void add_source(Request &req, Response &res) {
  Json body = json_body(req, res);
  if (!body)
    return;
  const char *url = onion_cjson::string_item(body.get(), "url", "");
  const char *name = onion_cjson::string_item(body.get(), "name", "");
  catalog::SourcesFile file = sources();
  std::string error;
  if (!catalog::add_source(&file, name, url, &error)) {
    if (error == "duplicate")
      fail(res, 409, "exists", "This source is already in the list.");
    else if (error == "limit")
      fail(res, 409, "limit", "No room for another source.");
    else
      fail(res, 400, "invalid_value", "Send {\"url\": \"https://...\"}.");
    return;
  }
  if (!catalog::save_sources_file(center::kSourcesPath, file)) {
    fail(res, 500, "io", "The source list could not be saved.");
    return;
  }
  ok(res, catalog_json(), 201);
}

void remove_source(Request &req, Response &res) {
  std::string source_id;
  if (!text_param(req, res, "source", &source_id, 16))
    return;
  catalog::SourcesFile file = sources();
  std::string url;
  for (const catalog::Source &source : file.sources) {
    if (!source.builtin && catalog::source_hash8(source.url) == source_id) {
      url = source.url;
      break;
    }
  }
  if (url.empty()) {
    fail(res, 404, "not_found", "No such added source.");
    return;
  }
  if (!catalog::remove_source(&file, url) ||
      !catalog::save_sources_file(center::kSourcesPath, file)) {
    fail(res, 500, "io", "The source list could not be saved.");
    return;
  }
  ok(res, catalog_json());
}

void get_task(Request &req, Response &res) {
  const center::Status status = center::Service::instance().status();
  uint32_t id = 0;
  if (task_param(req, res, status.task_id, &id))
    ok(res, task_json(status));
}

void cancel_task(Request &req, Response &res) {
  const center::Status status = center::Service::instance().status();
  uint32_t id = 0;
  if (!task_param(req, res, status.task_id, &id))
    return;
  if (!center::Service::instance().cancel(id)) {
    fail(res, 409, "not_running", "This task is not running.");
    return;
  }
  ok(res, task_json(center::Service::instance().status()));
}

}

void register_catalog() {
  route(Method::Get, "/api/v1/catalog", Authed, get_catalog);
  route(Method::Post, "/api/v1/catalog/refresh", Authed | Mutating, refresh);
  route(Method::Post, "/api/v1/catalog/sources",
        Authed | Mutating | Dangerous, add_source);
  route(Method::Delete, "/api/v1/catalog/sources/{source}",
        Authed | Mutating | Dangerous, remove_source);
  route(Method::Post, "/api/v1/catalog/{source}/{item}/install",
        Authed | Mutating, install);
  route(Method::Get, "/api/v1/catalog/tasks/{id}", Authed, get_task);
  route(Method::Delete, "/api/v1/catalog/tasks/{id}", Authed | Mutating,
        cancel_task);
}

}
