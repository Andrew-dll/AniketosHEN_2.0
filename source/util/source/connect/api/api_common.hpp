#pragma once

#include "connect/http.hpp"
#include "onion_cjson.hpp"
#include "payload_center/payload_center_service.hpp"

#include <aniketos/distribution.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace aniketos::update {
struct Status;
}

namespace aniketos::launcher {
struct Status;
}

namespace aniketos::cheats::sync {
struct CheatSyncStatus;
}

namespace remote_apps {
struct Meta;
}

namespace web::api {

constexpr const char *kPluginFolders = ANIKETOS_DIST_DATA_ROOT "/pluginloader";

using Json = std::unique_ptr<cJSON, void (*)(cJSON *)>;

inline Json json(cJSON *node) { return Json(node, cJSON_Delete); }

Json json_body(const Request &req, Response &res);

bool bridge_json(Response &res, const char *op, cJSON *args, int timeout_ms,
                 cJSON **out);

void bridge_fail(Response &res, const std::string &code);

void bridge_answer(Response &res, const char *op, cJSON *args, int timeout_ms);

bool trusted(const Request &req);

bool require_trusted(const Request &req, Response &res);

void changed(const char *domain);

bool text_param(const Request &req, Response &res, const char *name,
                std::string *out, size_t max_len = 128);

bool identity_allowed(const Request &req, Response &res);

cJSON *read_telemetry(cJSON *statics, int timeout_ms);

cJSON *task_json(const aniketos::payload_center::Status &status);
cJSON *update_json(const aniketos::update::Status &status);
cJSON *launcher_json(const aniketos::launcher::Status &status);
cJSON *cheats_json(const aniketos::cheats::sync::CheatSyncStatus &status);

bool task_param(const Request &req, Response &res, uint32_t current,
                uint32_t *out);

void start_live_events();

void upload_payload(Request &req, Response &res);
void upload_plugin(Request &req, Response &res);
void upload_sprx(Request &req, Response &res);

bool receive_large_file(Request &req, Response &res, const std::string &folder,
                        const std::string &name,
                        bool (*head_ok)(const uint8_t *, size_t), bool *replaced,
                        const char *bad_head = nullptr);

bool make_folders(const std::string &path);

bool may_start(const std::string &name, Response &res);

cJSON *payload_item(const std::string &id);

std::string running_title();

bool title_meta(const std::string &id, remote_apps::Meta *meta);

std::vector<std::pair<std::string, remote_apps::Meta>> installed_titles();

}
