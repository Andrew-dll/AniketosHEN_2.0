#include <aniketos/payload_catalog.hpp>

#include <aniketos/payload_catalog_policy.hpp>

#include <cJSON.hpp>

#include <cctype>
#include <cstddef>
#include <memory>
#include <string>
#include <string_view>
#include <utility>

namespace aniketos::payload_catalog {
namespace {

constexpr std::size_t kMaxShortField = 64;
constexpr std::size_t kMaxIconKey = 512;

std::string optional_string(const cJSON *object, const char *key) {
  const cJSON *value = cJSON_GetObjectItemCaseSensitive(object, key);
  if (!cJSON_IsString(value) || value->valuestring == nullptr)
    return {};
  return trim(value->valuestring);
}

bool required_string(const cJSON *object, const char *key, std::string *out) {
  const std::string value = optional_string(object, key);
  if (value.empty())
    return false;
  *out = value;
  return true;
}

std::string truncated_string(const cJSON *object, const char *key,
                             std::size_t maximum) {
  return truncate_utf8(optional_string(object, key), maximum);
}

std::string filename_from_url(std::string_view url) {
  const std::size_t end = url.find_first_of("?#");
  const std::string_view path = url.substr(0, end);
  const std::size_t scheme = path.find("://");
  const std::size_t host = scheme == std::string_view::npos ? 0 : scheme + 3;
  if (path.find('/', host) == std::string_view::npos)
    return {};
  const std::size_t slash = path.find_last_of('/');
  return std::string(path.substr(slash + 1));
}

bool parse_item(const cJSON *entry, Catalog *catalog) {
  if (!cJSON_IsObject(entry))
    return false;
  Item item;
  std::string raw_name;
  if (!required_string(entry, "name", &raw_name))
    return false;
  item.name = truncate_utf8(raw_name, kMaxItemName);
  std::string raw_url;
  if (!required_string(entry, "url", &raw_url))
    return false;
  if (raw_url.size() > kMaxItemUrl || !valid_url(raw_url))
    return false;
  item.url = std::move(raw_url);
  item.insecure = is_http_url(item.url);
  std::string id = optional_string(entry, "id");
  item.id = id.empty() ? slug(item.name) : truncate_utf8(id, kMaxItemName);
  if (item.id.empty())
    return false;
  item.filename = optional_string(entry, "filename");
  if (item.filename.empty())
    item.filename = filename_from_url(item.url);
  if (item.filename.size() > kMaxFilename)
    return false;
  if (!item.filename.empty() && !valid_filename(item.filename))
    return false;
  item.source = truncated_string(entry, "source", kMaxItemUrl);
  item.description = truncated_string(entry, "description", kMaxDescription);
  item.last_update = truncated_string(entry, "last_update", kMaxShortField);
  item.version = truncated_string(entry, "version", kMaxShortField);
  item.category = truncated_string(entry, "category", kMaxCategory);
  item.icon_key = truncated_string(entry, "icon_key", kMaxIconKey);
  const std::string raw_checksum = optional_string(entry, "checksum");
  if (!raw_checksum.empty()) {
    std::string normalized;
    if (!normalize_checksum(raw_checksum, &normalized))
      return false;
    item.checksum = std::move(normalized);
    item.has_checksum = true;
  }
  item.unsupported_binary = is_binary_filename(item.name) ||
                            is_binary_filename(item.filename);
  catalog->items.push_back(std::move(item));
  return true;
}

}

std::string truncate_utf8(std::string_view text, std::size_t maximum) {
  if (text.size() <= maximum)
    return std::string(text);
  std::size_t end = maximum;
  while (end > 0 &&
         (static_cast<unsigned char>(text[end]) & 0xc0u) == 0x80u)
    --end;
  return std::string(text.substr(0, end));
}

std::string item_match_key(const Item &item, std::string_view source_url) {
  if (!item.source.empty())
    return item.source;
  return std::string(source_url) + "#" + item.id;
}

ParseResult parse_catalog(std::string_view json) {
  ParseResult result;
  if (json.empty() || json.size() > kMaxCatalogBytes) {
    result.error = "size";
    return result;
  }
  const char *end = nullptr;
  const char *const limit = json.data() + json.size();
  std::unique_ptr<cJSON, decltype(&cJSON_Delete)> root(
      cJSON_ParseWithLengthOpts(json.data(), json.size(), &end, 0),
      &cJSON_Delete);
  if (root) {
    while (end < limit && std::isspace(static_cast<unsigned char>(*end)))
      ++end;
    if (end != limit)
      root.reset();
  }
  if (!root) {
    result.error = "json";
    return result;
  }
  const cJSON *items = root.get();
  if (cJSON_IsObject(root.get())) {
    result.catalog.name =
        truncate_utf8(optional_string(root.get(), "name"), kMaxNameLength);
    result.catalog.icons_url =
        truncate_utf8(optional_string(root.get(), "icons_url"), kMaxItemUrl);
    items = cJSON_GetObjectItemCaseSensitive(root.get(), "payloads");
    if (!items) {
      result.error = "payloads";
      return result;
    }
  }
  if (!cJSON_IsArray(items)) {
    result.error = "array";
    return result;
  }
  const int count = cJSON_GetArraySize(items);
  if (static_cast<std::size_t>(count) > kMaxItems) {
    result.error = "items";
    return result;
  }
  result.catalog.items.reserve(static_cast<std::size_t>(count));
  const cJSON *entry = nullptr;
  cJSON_ArrayForEach(entry, items) {
    if (!parse_item(entry, &result.catalog)) {
      ++result.skipped;
    }
  }
  if (result.catalog.items.empty() && result.skipped > 0) {
    result.error = "entries";
    return result;
  }
  result.ok = true;
  return result;
}

}
