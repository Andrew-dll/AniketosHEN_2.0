#pragma once

#include "onion_cjson.hpp"
#include "remote_apps.hpp"

#include <algorithm>
#include <cstddef>
#include <ctime>
#include <string>
#include <string_view>
#include <vector>

namespace remote_presence {

enum Show { kShowFull = 0, kShowGame = 1, kShowMinimal = 2 };

constexpr size_t kMaxHidden = 20;

struct Trophies {
  bool known = false;
  int earned = 0, total = 0, percent = 0;
  bool platinum = false;
  std::string last_name;
  long long last_at = 0;
  bool operator==(const Trophies &) const = default;
};

struct State {
  bool enabled = false;
  std::string title_id, name, platform;
  std::string content_id, version, category;
  time_t since = 0;
  Trophies trophies;
  int show = kShowFull;
  std::string hidden;
  std::string hen_version, model;
};

inline std::string line(const std::string &title_id) {
  return (title_id.empty() ? std::string("No game running") : title_id) + "\n";
}

inline bool lookup_id(std::string_view id) {
  if (id.size() != 9)
    return false;
  for (size_t i = 0; i < id.size(); ++i) {
    const char c = id[i];
    if (i < 4 ? !(c >= 'A' && c <= 'Z') : !(c >= '0' && c <= '9'))
      return false;
  }
  return true;
}

inline const char *platform(const std::string &id, const remote_apps::Meta *meta) {
  if (meta)
    return meta->category == "homebrew" ? "homebrew" : meta->platform == "ps4" ? "ps4" : "ps5";
  if (id.compare(0, 4, "NPXS") == 0)
    return "ps5";
  if (!remote_apps::sony_prefix(id))
    return "homebrew";
  static const char *const kPs4Prefixes[] = {
      "CUSA", "CUSB", "CUSC", "PCAS", "PCJS", "PCKS", "PLAS", "PLJM", "PLJS", "PLKS"};
  for (const char *prefix : kPs4Prefixes)
    if (id.compare(0, 4, prefix) == 0)
      return "ps4";
  return "ps5";
}

inline std::vector<std::string> hidden_ids(std::string_view list) {
  std::vector<std::string> ids;
  while (!list.empty()) {
    const size_t comma = list.find(',');
    const std::string_view id = list.substr(0, comma);
    if (remote_apps::valid_title_id(id) && ids.size() < kMaxHidden &&
        std::find_if(ids.begin(), ids.end(), [&](const std::string &seen) {
          return seen == id;
        }) == ids.end())
      ids.emplace_back(id);
    list = comma == std::string_view::npos ? std::string_view() : list.substr(comma + 1);
  }
  return ids;
}

inline bool is_hidden(std::string_view list, const std::string &id) {
  for (const std::string &hidden_id : hidden_ids(list))
    if (hidden_id == id)
      return true;
  return false;
}

inline bool set_hidden(std::string *list, const std::string &id, bool hidden) {
  if (!remote_apps::valid_title_id(id))
    return false;
  const std::vector<std::string> ids = hidden_ids(*list);
  std::string updated;
  bool present = false;
  for (const std::string &hidden_id : ids) {
    if (hidden_id == id) {
      present = true;
      if (!hidden)
        continue;
    }
    if (!updated.empty())
      updated += ',';
    updated += hidden_id;
  }
  if (hidden && !present) {
    if (ids.size() >= kMaxHidden)
      return false;
    if (!updated.empty())
      updated += ',';
    updated += id;
  }
  *list = updated;
  return true;
}

inline const char *privacy(int show, bool hidden) {
  if (hidden || show == kShowMinimal)
    return "minimal";
  return show == kShowGame ? "game" : "full";
}

inline const char *privacy(const State &state) {
  return privacy(state.show, !state.title_id.empty() && is_hidden(state.hidden, state.title_id));
}

inline std::string store_url(const std::string &id, const std::string &category,
                             const std::string &content_id) {
  const auto is_upper = [](char c) { return c >= 'A' && c <= 'Z'; };
  const auto is_digit = [](char c) { return c >= '0' && c <= '9'; };
  const std::string &cid = content_id;
  if (!remote_apps::valid_title_id(id) || !remote_apps::sony_prefix(id) ||
      category == "homebrew" || cid.size() != 36 ||
      !is_upper(cid[0]) || !is_upper(cid[1]) || cid[6] != '-' ||
      cid.compare(7, 9, id) != 0 || cid[16] != '_' || !is_digit(cid[17]) ||
      !is_digit(cid[18]) || cid[19] != '-')
    return {};
  for (size_t i = 2; i < 6; ++i)
    if (!is_digit(cid[i]))
      return {};
  for (size_t i = 20; i < 36; ++i)
    if (!is_upper(cid[i]) && !is_digit(cid[i]))
      return {};
  return "https://store.playstation.com/product/" + cid;
}

inline const char *model_name(std::string_view hardware) {
  if (hardware.compare(0, 5, "CFI-7") == 0)
    return "PS5 Pro";
  if (hardware.compare(0, 5, "CFI-2") == 0)
    return "PS5 Slim";
  return "PS5";
}

inline int trophy_percent(const cJSON *earned, const cJSON *total) {
  const auto points = [](const cJSON *counts) -> long long {
    return 180LL * onion_cjson::int_item(counts, "platinum", 0) +
           90LL * onion_cjson::int_item(counts, "gold", 0) +
           30LL * onion_cjson::int_item(counts, "silver", 0) +
           15LL * onion_cjson::int_item(counts, "bronze", 0);
  };
  const long long all_points = points(total);
  const long long earned_points = points(earned);
  if (all_points <= 0 || earned_points <= 0)
    return 0;
  return static_cast<int>(std::min<long long>(100, earned_points * 100 / all_points));
}

inline Trophies trophies_from(const cJSON *reply) {
  Trophies result;
  const cJSON *earned = onion_cjson::item(reply, "earned");
  const cJSON *total = onion_cjson::item(reply, "total");
  if (!cJSON_IsObject(earned) || !cJSON_IsObject(total))
    return result;
  result.known = true;
  result.earned = onion_cjson::int_item(earned, "all", 0);
  result.total = onion_cjson::int_item(total, "all", 0);
  result.platinum = onion_cjson::int_item(earned, "platinum", 0) > 0;
  result.percent = trophy_percent(earned, total);
  const cJSON *last = onion_cjson::item(reply, "last");
  result.last_name = onion_cjson::string_item(last, "name", "");
  const cJSON *last_at = onion_cjson::item(last, "at");
  result.last_at = cJSON_IsNumber(last_at) ? static_cast<long long>(last_at->valuedouble) : 0;
  if (result.last_name.empty())
    result.last_at = 0;
  return result;
}

inline cJSON *to_json(const State &state, time_t now = time(nullptr)) {
  cJSON *output = cJSON_CreateObject();
  cJSON_AddBoolToObject(output, "enabled", state.enabled);
  const bool playing = !state.title_id.empty();
  const std::string level = privacy(state);
  cJSON_AddStringToObject(output, "state", playing ? "playing" : "idle");
  cJSON_AddStringToObject(output, "privacy", level.c_str());
  const bool named = playing && level != "minimal";
  const auto add_text = [&](const char *key, const std::string &value, bool shown) {
    if (shown)
      cJSON_AddStringToObject(output, key, value.c_str());
    else
      cJSON_AddNullToObject(output, key);
  };
  const std::string store = store_url(state.title_id, state.category, state.content_id);
  add_text("title_id", state.title_id, named);
  add_text("name", state.name.empty() ? state.title_id : state.name, named);
  add_text("platform", state.platform, named);
  add_text("version", state.version, named && !state.version.empty());
  add_text("content_id", state.content_id, named && !store.empty());
  add_text("store_url", store, named && !store.empty());
  if (playing) {
    cJSON_AddNumberToObject(output, "since", static_cast<double>(state.since));
    cJSON_AddNumberToObject(
        output, "elapsed",
        static_cast<double>(now > state.since ? now - state.since : 0));
  } else {
    cJSON_AddNullToObject(output, "since");
    cJSON_AddNullToObject(output, "elapsed");
  }
  cJSON_AddNullToObject(output, "icon_url");
  add_text("icon", "/api/v1/apps/" + state.title_id + "/icon", named);
  if (named && level == "full" && state.trophies.known) {
    const Trophies &trophies = state.trophies;
    cJSON *trophy_json = cJSON_AddObjectToObject(output, "trophies");
    cJSON_AddNumberToObject(trophy_json, "earned", trophies.earned);
    cJSON_AddNumberToObject(trophy_json, "total", trophies.total);
    cJSON_AddNumberToObject(trophy_json, "percent", trophies.percent);
    cJSON_AddBoolToObject(trophy_json, "platinum", trophies.platinum);
    if (trophies.last_name.empty()) {
      cJSON_AddNullToObject(trophy_json, "last");
    } else {
      cJSON *last = cJSON_AddObjectToObject(trophy_json, "last");
      cJSON_AddStringToObject(last, "name", trophies.last_name.c_str());
      cJSON_AddNumberToObject(last, "at", static_cast<double>(trophies.last_at));
      cJSON_AddNumberToObject(
          last, "ago",
          static_cast<double>(now > trophies.last_at && trophies.last_at > 0
                                  ? now - trophies.last_at
                                  : 0));
    }
  } else {
    cJSON_AddNullToObject(output, "trophies");
  }
  cJSON_AddStringToObject(output, "hen_version", state.hen_version.c_str());
  cJSON_AddStringToObject(output, "model", state.model.c_str());
  return output;
}

}
