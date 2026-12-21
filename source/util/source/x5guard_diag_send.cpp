/* Copyright (C) 2026 OnionHEN / LightningMods */

#include "x5guard_diag_send.hpp"

#include <aniketos/report.h>
#include <onion_cjson.hpp>

#include <cstddef>
#include <string>
#include <utility>

namespace aniketos::x5guard_diag {

namespace {

using onion_cjson::item;

std::string scrub(const std::string &text) {
  std::string out(text.size() * 4 + 32, '\0');
  out.resize(aniketos_report_sanitize(text.data(), text.size(), out.data(),
                                      out.size(), nullptr));
  return out;
}

std::string clip_utf8(std::string text, size_t cap) {
  if (text.size() <= cap)
    return text;
  while (cap > 0 && (static_cast<unsigned char>(text[cap]) & 0xC0) == 0x80)
    --cap;
  text.resize(cap);
  return text;
}

void scrub_strings(cJSON *node) {
  for (cJSON *child = node ? node->child : nullptr; child; child = child->next) {
    if (cJSON_IsString(child) && child->valuestring)
      cJSON_SetValuestring(child, scrub(child->valuestring).c_str());
    else
      scrub_strings(child);
  }
}

bool fit(const cJSON *tree, size_t max_bytes, std::string &out) {
  std::string text = scrub(onion_cjson::Printed(tree).str());
  if (text.size() > max_bytes || !onion_cjson::Root(text))
    return false;
  out = std::move(text);
  return true;
}

bool is_bad_component(const cJSON *component) {
  return onion_cjson::int_item(component, "misses") > 0 ||
         cJSON_GetArraySize(item(component, "features_off")) > 0;
}

template <typename F> void for_each_missing(cJSON *components, F action) {
  cJSON *component = nullptr;
  cJSON_ArrayForEach(component, components) {
    cJSON *entry = nullptr;
    cJSON_ArrayForEach(entry, item(component, "missing"))
      action(entry);
  }
}

bool drop_latest_missing(cJSON *components) {
  cJSON *longest = nullptr;
  cJSON *component = nullptr;
  cJSON_ArrayForEach(component, components) {
    cJSON *missing = item(component, "missing");
    if (cJSON_GetArraySize(missing) > cJSON_GetArraySize(longest))
      longest = missing;
  }
  if (!longest)
    return false;

  int latest_index = 0;
  int latest_time = -1;
  int index = 0;
  cJSON *entry = nullptr;
  cJSON_ArrayForEach(entry, longest) {
    const int first_s = onion_cjson::int_item(entry, "first_s");
    if (first_s >= latest_time) {
      latest_time = first_s;
      latest_index = index;
    }
    ++index;
  }
  cJSON_DeleteItemFromArray(longest, latest_index);
  return true;
}

void set_number(cJSON *tree, const char *key, double value) {
  if (cJSON *number = item(tree, key))
    cJSON_SetNumberValue(number, value);
  else
    cJSON_AddNumberToObject(tree, key, value);
}

std::string make_summary(const cJSON *full, const cJSON *components) {
  const std::string firmware =
      clip_utf8(onion_cjson::string_item(full, "firmware", ""), 48);
  const std::string model =
      clip_utf8(onion_cjson::string_item(full, "model", ""), 48);
  const cJSON *misses = item(full, "misses");

  std::string names;
  const cJSON *component = nullptr;
  cJSON_ArrayForEach(component, components) {
    if (is_bad_component(component) && names.size() < 200)
      names += (names.empty() ? "" : ", ") +
               clip_utf8(onion_cjson::string_item(component, "name", "?"), 48);
  }

  std::string out;
  if (!firmware.empty())
    out += "firmware: " + firmware + "\n";
  out += "x5Guard diagnostics: " +
         (cJSON_IsNumber(misses) ? std::to_string(misses->valueint)
                                 : std::string("?")) +
         " lookups missing";
  if (!names.empty())
    out += " in " + names;
  if (!model.empty())
    out += " (" + model + ")";
  return out + ".\n";
}

}

Sent ForReport(const std::string &full_json, size_t max_bytes) {
  Sent sent;
  onion_cjson::Root full(full_json);
  const cJSON *components = item(full.get(), "components");
  sent.summary = make_summary(full.get(), components);
  if (!cJSON_IsArray(components) || sent.summary.size() >= max_bytes)
    return sent;

  const size_t budget = max_bytes - sent.summary.size();
  cJSON *tree = cJSON_CreateObject();
  for (const cJSON *field = full.get()->child; field; field = field->next)
    if (field != components)
      cJSON_AddItemToObject(tree, field->string, cJSON_Duplicate(field, true));
  cJSON_AddNumberToObject(tree, "compact", 1);
  cJSON *bad = cJSON_AddArrayToObject(tree, "components");
  cJSON *ok = cJSON_AddObjectToObject(tree, "ok");

  const cJSON *component = nullptr;
  cJSON_ArrayForEach(component, components) {
    if (is_bad_component(component))
      cJSON_AddItemToArray(bad, cJSON_Duplicate(component, true));
    else
      cJSON_AddNumberToObject(ok, onion_cjson::string_item(component, "name", "?"),
                              onion_cjson::int_item(component, "hits"));
  }
  scrub_strings(tree);

  bool fits = fit(tree, budget, sent.json);
  if (!fits) {
    cJSON_AddNumberToObject(tree, "truncated", 1);
    const int ok_count = cJSON_GetArraySize(ok);
    cJSON_DeleteItemFromObjectCaseSensitive(tree, "ok");
    cJSON_AddNumberToObject(tree, "ok_components", ok_count);
    for_each_missing(bad, [](cJSON *entry) {
      cJSON_DeleteItemFromObjectCaseSensitive(entry, "last_detail");
    });
    fits = fit(tree, budget, sent.json);
  }
  if (!fits) {
    for_each_missing(bad, [](cJSON *entry) {
      if (cJSON *detail = item(entry, "detail"); cJSON_IsString(detail))
        cJSON_SetValuestring(detail, clip_utf8(detail->valuestring, 48).c_str());
    });
    fits = fit(tree, budget, sent.json);
  }
  if (!fits) {
    for_each_missing(bad, [](cJSON *entry) {
      cJSON_DeleteItemFromObjectCaseSensitive(entry, "detail");
    });
    fits = fit(tree, budget, sent.json);
  }
  for (int dropped = 1; !fits && drop_latest_missing(bad); ++dropped) {
    set_number(tree, "dropped_missing", dropped);
    fits = fit(tree, budget, sent.json);
  }
  for (int dropped = 1; !fits && cJSON_GetArraySize(bad) > 0; ++dropped) {
    cJSON_DeleteItemFromArray(bad, cJSON_GetArraySize(bad) - 1);
    set_number(tree, "dropped_components", dropped);
    fits = fit(tree, budget, sent.json);
  }
  cJSON_Delete(tree);
  return sent;
}

}
