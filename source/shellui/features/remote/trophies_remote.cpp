#include "remote_internal.hpp"

#include "aniketos_shell/games/trophy_tools.hpp"
#include "onion_cjson.hpp"
#include "remote_apps.hpp"
#include "remote_trophies.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace RemoteBridge::detail {
namespace {

namespace tt = TrophyTools;

struct TrophyJob {
  std::mutex mutex;
  uint32_t id = 0;
  bool finished = true;
  bool all = false;
  bool locking = false;
  std::string set_id;
  std::string set_name;
  size_t total = 0;
  std::vector<tt::UnlockResult> results;
};
TrophyJob g_job;

const char *status_code(tt::Status status) {
  switch (status) {
  case tt::Status::NoUser:
    return "no_user";
  case tt::Status::Unsupported:
    return "unsupported";
  case tt::Status::NotFound:
    return "not_found";
  default:
    return "failed";
  }
}

bool fail(tt::Status status, std::string &code) {
  code = status_code(status);
  return false;
}

cJSON *counts_json(const tt::Counts &counts) {
  cJSON *object = cJSON_CreateObject();
  cJSON_AddNumberToObject(object, "platinum", counts.platinum);
  cJSON_AddNumberToObject(object, "gold", counts.gold);
  cJSON_AddNumberToObject(object, "silver", counts.silver);
  cJSON_AddNumberToObject(object, "bronze", counts.bronze);
  cJSON_AddNumberToObject(object, "all", counts.all());
  return object;
}

void add_time(cJSON *object, const char *key, uint64_t tick) {
  const long long timestamp = remote_trophies::unix_time(tick);
  if (timestamp > 0)
    cJSON_AddNumberToObject(object, key, static_cast<double>(timestamp));
  else
    cJSON_AddNullToObject(object, key);
}

cJSON *set_json(const tt::SetInfo &set) {
  cJSON *object = cJSON_CreateObject();
  cJSON_AddStringToObject(object, "id", set.id.c_str());
  cJSON_AddStringToObject(object, "platform", set.ps5 ? "ps5" : "ps4");
  cJSON_AddStringToObject(object, "name", set.name.c_str());
  cJSON_AddItemToObject(object, "total", counts_json(set.total));
  cJSON_AddItemToObject(object, "earned", counts_json(set.earned));
  add_time(object, "updated", set.updated);
  return object;
}

cJSON *result_json(const tt::UnlockResult &result) {
  cJSON *object = cJSON_CreateObject();
  if (result.trophy < 0)
    cJSON_AddNullToObject(object, "id");
  else
    cJSON_AddNumberToObject(object, "id", result.trophy);
  cJSON_AddBoolToObject(object, "ok", result.error == 0);
  cJSON_AddBoolToObject(object, "already", result.already);
  if (result.error == 0) {
    cJSON_AddNullToObject(object, "error");
  } else {
    char hex[16];
    std::snprintf(hex, sizeof(hex), "0x%08X",
                  static_cast<unsigned>(result.error));
    cJSON_AddStringToObject(object, "error", hex);
  }
  return object;
}

cJSON *job_json() {
  cJSON *object = cJSON_CreateObject();
  cJSON_AddNumberToObject(object, "job", g_job.id);
  cJSON_AddStringToObject(object, "id", g_job.set_id.c_str());
  cJSON_AddStringToObject(object, "name", g_job.set_name.c_str());
  cJSON_AddBoolToObject(object, "all", g_job.all);
  cJSON_AddBoolToObject(object, "lock", g_job.locking);
  cJSON_AddBoolToObject(object, "finished", g_job.finished);
  cJSON_AddNumberToObject(object, "done",
                          static_cast<double>(g_job.results.size()));
  cJSON_AddNumberToObject(object, "total", static_cast<double>(g_job.total));
  cJSON *list = cJSON_AddArrayToObject(object, "results");
  for (const tt::UnlockResult &result : g_job.results)
    cJSON_AddItemToArray(list, result_json(result));
  return object;
}

void on_job_step(uint32_t id, const tt::SetInfo &set,
                 const std::vector<tt::UnlockResult> &results, size_t total,
                 bool finished) {
  std::string event;
  {
    std::lock_guard<std::mutex> lock(g_job.mutex);
    if (id != g_job.id)
      return;
    g_job.set_name = set.name;
    g_job.results = results;
    g_job.total = total;
    g_job.finished = finished;
    if (finished) {
      event = onion_cjson::print_owned(job_json());
    } else {
      cJSON *object = cJSON_CreateObject();
      cJSON_AddNumberToObject(object, "job", id);
      cJSON_AddStringToObject(object, "id", g_job.set_id.c_str());
      cJSON_AddBoolToObject(object, "lock", g_job.locking);
      cJSON_AddBoolToObject(object, "finished", false);
      cJSON_AddNumberToObject(object, "done",
                              static_cast<double>(results.size()));
      cJSON_AddNumberToObject(object, "total", static_cast<double>(total));
      if (!results.empty())
        cJSON_AddItemToObject(object, "last", result_json(results.back()));
      event = onion_cjson::print_owned(object);
    }
  }
  remote_emit("trophies", event);
}

bool parse_set_id(const onion_cjson::Root &root, std::string &id,
                  std::string &code) {
  id = onion_cjson::string_item(root.get(), "id", "");
  if (remote_trophies::valid_set_id(id))
    return true;
  code = "bad_request";
  return false;
}

bool op_titles(const std::string &, std::string &result, std::string &code) {
  std::vector<tt::SetInfo> sets;
  const tt::Status status = tt::ListSets(&sets);
  if (status != tt::Status::Ok)
    return fail(status, code);
  std::stable_sort(sets.begin(), sets.end(),
                   [](const tt::SetInfo &left, const tt::SetInfo &right) {
                     return left.updated > right.updated;
                   });
  cJSON *object = cJSON_CreateObject();
  cJSON *items = cJSON_AddArrayToObject(object, "items");
  for (const tt::SetInfo &set : sets)
    cJSON_AddItemToArray(items, set_json(set));
  result = onion_cjson::print_owned(object);
  return true;
}

bool op_title(const std::string &args, std::string &result, std::string &code) {
  onion_cjson::Root root(args);
  std::string id;
  if (!parse_set_id(root, id, code))
    return false;
  tt::SetInfo set;
  std::vector<tt::TrophyInfo> trophies;
  const tt::Status status = tt::ReadSet(id, &set, &trophies);
  if (status != tt::Status::Ok)
    return fail(status, code);
  cJSON *object = set_json(set);
  cJSON *list = cJSON_AddArrayToObject(object, "trophies");
  for (const tt::TrophyInfo &trophy : trophies) {
    cJSON *item = cJSON_CreateObject();
    cJSON_AddNumberToObject(item, "id", trophy.id);
    cJSON_AddStringToObject(item, "name", trophy.name.c_str());
    cJSON_AddStringToObject(item, "description", trophy.description.c_str());
    cJSON_AddStringToObject(item, "grade",
                            remote_trophies::grade_name(trophy.grade));
    cJSON_AddNumberToObject(item, "group", trophy.group);
    cJSON_AddBoolToObject(item, "hidden", trophy.hidden);
    cJSON_AddBoolToObject(item, "unlocked", trophy.unlocked);
    add_time(item, "unlocked_at", trophy.unlocked ? trophy.unlocked_at : 0);
    cJSON_AddItemToArray(list, item);
  }
  result = onion_cjson::print_owned(object);
  return true;
}

bool op_icon(const std::string &args, std::string &result, std::string &code) {
  onion_cjson::Root root(args);
  std::string id;
  if (!parse_set_id(root, id, code))
    return false;
  const cJSON *trophy_item = onion_cjson::item(root.get(), "trophy");
  int trophy_id = -1;
  if (trophy_item) {
    if (!cJSON_IsNumber(trophy_item)) {
      code = "bad_request";
      return false;
    }
    const double value = trophy_item->valuedouble;
    if (!std::isfinite(value) || value < 0 ||
        value > remote_trophies::kMaxTrophyId || value != std::trunc(value)) {
      code = "bad_request";
      return false;
    }
    trophy_id = static_cast<int>(value);
  }
  std::string png;
  const tt::Status status = tt::ReadIcon(id, trophy_id, &png);
  if (status != tt::Status::Ok)
    return fail(status, code);
  cJSON *object = cJSON_CreateObject();
  cJSON_AddStringToObject(
      object, "png",
      remote_trophies::base64(reinterpret_cast<const uint8_t *>(png.data()),
                              png.size())
          .c_str());
  result = onion_cjson::print_owned(object);
  return true;
}

bool start_job(const std::string &args, std::string &result, std::string &code,
               bool locking) {
  onion_cjson::Root root(args);
  std::string id;
  std::string parse_error;
  bool all = false;
  std::vector<int> ids;
  if (!parse_set_id(root, id, code))
    return false;
  if (!remote_trophies::parse_unlock(root.get(), &all, &ids, &parse_error)) {
    code = "bad_request";
    return false;
  }
  uint32_t number = 0;
  {
    std::lock_guard<std::mutex> lock(g_job.mutex);
    if (!g_job.finished) {
      code = "busy";
      return false;
    }
    number = ++g_job.id;
    g_job.finished = false;
    g_job.all = all;
    g_job.locking = locking;
    g_job.set_id = id;
    g_job.set_name.clear();
    g_job.total = all ? 1 : ids.size();
    g_job.results.clear();
  }
  const tt::Status status = tt::RequestUnlock(
      number, id, std::move(ids), on_job_step, !locking);
  std::lock_guard<std::mutex> lock(g_job.mutex);
  if (status != tt::Status::Ok) {
    g_job.finished = true;
    return fail(status, code);
  }
  cJSON *object = cJSON_CreateObject();
  cJSON_AddNumberToObject(object, "job", number);
  result = onion_cjson::print_owned(object);
  return true;
}

bool op_unlock(const std::string &args, std::string &result,
               std::string &code) {
  return start_job(args, result, code, false);
}

bool op_lock(const std::string &args, std::string &result, std::string &code) {
  return start_job(args, result, code, true);
}

bool op_job(const std::string &args, std::string &result, std::string &code) {
  onion_cjson::Root root(args);
  const cJSON *job_number = onion_cjson::item(root.get(), "job");
  std::lock_guard<std::mutex> lock(g_job.mutex);
  if (!cJSON_IsNumber(job_number) || g_job.id == 0 ||
      job_number->valuedouble != g_job.id) {
    code = "not_found";
    return false;
  }
  result = onion_cjson::print_owned(job_json());
  return true;
}

bool op_progress(const std::string &args, std::string &result,
                 std::string &code) {
  onion_cjson::Root root(args);
  const std::string title_id =
      onion_cjson::string_item(root.get(), "title_id", "");
  if (!remote_apps::valid_title_id(title_id)) {
    code = "bad_request";
    return false;
  }
  tt::TitleProgress progress;
  const tt::Status status = tt::ReadProgress(title_id, &progress);
  if (status != tt::Status::Ok)
    return fail(status, code);
  cJSON *object = set_json(progress.set);
  if (progress.last_name.empty()) {
    cJSON_AddNullToObject(object, "last");
  } else {
    cJSON *last = cJSON_AddObjectToObject(object, "last");
    cJSON_AddStringToObject(last, "name", progress.last_name.c_str());
    add_time(last, "at", progress.last_at);
  }
  result = onion_cjson::print_owned(object);
  return true;
}

}

void trophies_register() {
  remote_register("trophies.titles", op_titles, false);
  remote_register("trophies.title", op_title, false);
  remote_register("trophies.icon", op_icon, false);
  remote_register("trophies.unlock", op_unlock, false);
  remote_register("trophies.lock", op_lock, false);
  remote_register("trophies.job", op_job, false);
  remote_register("trophies.progress", op_progress, false);
}

}
