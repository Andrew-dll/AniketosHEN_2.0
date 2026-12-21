#include "api_common.hpp"
#include "connect/api.hpp"
#include "connect/look_rules.hpp"

#include <cstdint>
#include <cstdio>
#include <fcntl.h>
#include <string>
#include <sys/stat.h>
#include <unistd.h>

namespace web::api {
namespace {

namespace rules = web::look_rules;
using rules::Use;

constexpr int kBridgeTimeoutMs = 3000;
constexpr int kSetAvatarTimeoutMs = 5000;
constexpr const char *kDefaultAvatar = "default";

std::string base_name(const std::string &path) {
  const size_t slash = path.rfind('/');
  return slash == std::string::npos ? path : path.substr(slash + 1);
}

std::string file_stamp(const std::string &path, const struct stat &st) {
  uint32_t hash = 2166136261u;
  for (const char c : path)
    hash = (hash ^ static_cast<uint8_t>(c)) * 16777619u;
  char out[64];
  std::snprintf(out, sizeof(out), "%x%llx%llx", static_cast<unsigned int>(hash),
                static_cast<unsigned long long>(st.st_mtime),
                static_cast<unsigned long long>(st.st_size));
  return out;
}

std::string checked_path(const char *shellui_path, Use use, struct stat *st) {
  if (!shellui_path || !*shellui_path)
    return {};
  const std::string path = rules::util_path(shellui_path);
  if (!rules::allowed(path, use) || stat(path.c_str(), st) != 0 ||
      !S_ISREG(st->st_mode) || st->st_size <= 0)
    return {};
  return path;
}

void add_media_url(cJSON *object, const char *key, const char *shellui_path, Use use,
                   const std::string &base) {
  struct stat st {};
  const std::string path = checked_path(shellui_path, use, &st);
  if (path.empty())
    cJSON_AddNullToObject(object, key);
  else
    cJSON_AddStringToObject(object, key, (base + "?v=" + file_stamp(path, st)).c_str());
}

void serve_file(Request &req, Response &res, const std::string &path) {
  const int fd = path.empty() ? -1 : open(path.c_str(), O_RDONLY);
  struct stat st {};
  if (fd < 0 || fstat(fd, &st) != 0 || !S_ISREG(st.st_mode)) {
    if (fd >= 0)
      close(fd);
    fail(res, 404, "not_found", "There is no such picture or video now.");
    return;
  }
  const long long size = static_cast<long long>(st.st_size);
  long long first = 0;
  long long last = size - 1;
  const auto range = req.headers.find("range");
  const std::string range_header =
      range == req.headers.end() ? std::string() : range->second;
  switch (rules::parse_range(range_header, size, &first, &last)) {
  case rules::Range::Unsatisfiable:
    close(fd);
    fail(res, 416, "range_not_satisfiable", "Ask for one byte range inside the file.");
    res.headers.emplace_back("Content-Range", "bytes */" + std::to_string(size));
    return;
  case rules::Range::Part:
    res.status = 206;
    res.headers.emplace_back("Content-Range",
                             "bytes " + std::to_string(first) + "-" +
                                 std::to_string(last) + "/" + std::to_string(size));
    break;
  case rules::Range::Whole:
    break;
  }
  res.content_type = rules::media_type(path);
  res.headers.emplace_back("Accept-Ranges", "bytes");
  res.headers.emplace_back("Cache-Control", "private, max-age=3600");
  res.file_fd = fd;
  res.file_offset = first;
  res.file_length = last - first + 1;
}

void get_look(Request &, Response &res) {
  cJSON *reply = nullptr;
  if (!bridge_json(res, "look.get", nullptr, kBridgeTimeoutMs, &reply))
    return;
  Json look = json(reply);
  cJSON *data = cJSON_CreateObject();

  const cJSON *shown = onion_cjson::item(look.get(), "background");
  const char *shown_path = onion_cjson::string_item(shown, "path", "");
  cJSON *background = cJSON_AddObjectToObject(data, "background");
  struct stat st {};
  const std::string path = checked_path(shown_path, Use::Background, &st);
  const char *kind =
      path.empty() ? "none" : onion_cjson::string_item(shown, "kind", "none");
  cJSON_AddStringToObject(background, "kind", kind);
  add_media_url(background, "url", shown_path, Use::Background,
                "/api/v1/console/look/background");
  if (path.empty())
    cJSON_AddNullToObject(background, "type");
  else
    cJSON_AddStringToObject(background, "type", rules::media_type(path));

  cJSON *particles =
      cJSON_DetachItemFromObjectCaseSensitive(look.get(), "particles");
  if (!cJSON_IsObject(particles)) {
    cJSON_Delete(particles);
    particles = cJSON_CreateObject();
    cJSON_AddBoolToObject(particles, "enabled", false);
  }
  Json textures =
      json(cJSON_DetachItemFromObjectCaseSensitive(particles, "textures"));
  cJSON *image_urls = cJSON_AddArrayToObject(particles, "image_urls");
  cJSON *named_textures = cJSON_AddArrayToObject(particles, "textures");
  int index = 0;
  const cJSON *texture = nullptr;
  cJSON_ArrayForEach(texture, textures.get()) {
    struct stat texture_stat {};
    const char *texture_path =
        cJSON_IsString(texture) ? texture->valuestring : nullptr;
    const std::string file = checked_path(texture_path, Use::Particle, &texture_stat);
    if (!file.empty()) {
      const std::string url =
          "/api/v1/console/look/particles/" + std::to_string(index) + "?v=" +
          file_stamp(file, texture_stat);
      cJSON_AddItemToArray(image_urls, cJSON_CreateString(url.c_str()));
      cJSON *item = cJSON_CreateObject();
      const std::string name = base_name(file);
      cJSON_AddStringToObject(item, "name", name.c_str());
      cJSON_AddStringToObject(item, "url", url.c_str());
      cJSON_AddItemToArray(named_textures, item);
    }
    ++index;
  }
  cJSON_AddItemToObject(data, "particles", particles);
  ok(res, data);
}

void get_background(Request &req, Response &res) {
  cJSON *reply = nullptr;
  if (!bridge_json(res, "look.get", nullptr, kBridgeTimeoutMs, &reply))
    return;
  Json look = json(reply);
  struct stat st {};
  const char *path = onion_cjson::string_item(
      onion_cjson::item(look.get(), "background"), "path", "");
  serve_file(req, res, checked_path(path, Use::Background, &st));
}

void get_particle(Request &req, Response &res) {
  const auto param = req.params.find("n");
  const std::string number =
      param == req.params.end() ? std::string() : param->second;
  long long value = 0;
  if (number.size() > 3 || !rules::digits(number, &value)) {
    fail(res, 400, "invalid_param", "Not a picture number.");
    return;
  }
  cJSON *reply = nullptr;
  if (!bridge_json(res, "look.get", nullptr, kBridgeTimeoutMs, &reply))
    return;
  Json look = json(reply);
  const cJSON *texture = cJSON_GetArrayItem(
      onion_cjson::item(onion_cjson::item(look.get(), "particles"), "textures"),
      static_cast<int>(value));
  struct stat st {};
  const char *texture_path =
      cJSON_IsString(texture) ? texture->valuestring : nullptr;
  serve_file(req, res, checked_path(texture_path, Use::Particle, &st));
}

void get_account(Request &req, Response &res) {
  if (!identity_allowed(req, res))
    return;
  cJSON *reply = nullptr;
  if (!bridge_json(res, "account.get", nullptr, kBridgeTimeoutMs, &reply))
    return;
  Json account = json(reply);
  cJSON *data = cJSON_CreateObject();
  cJSON_AddStringToObject(data, "name",
                          onion_cjson::string_item(account.get(), "name", ""));
  cJSON_AddStringToObject(data, "system_name",
                          onion_cjson::string_item(account.get(), "system_name", ""));
  add_media_url(data, "avatar_url",
                onion_cjson::string_item(account.get(), "avatar", ""), Use::Avatar,
                "/api/v1/console/account/avatar");
  cJSON_AddBoolToObject(data, "avatar_custom",
                        onion_cjson::bool_item(account.get(), "custom"));
  ok(res, data);
}

void get_avatar(Request &req, Response &res) {
  if (!identity_allowed(req, res))
    return;
  cJSON *reply = nullptr;
  if (!bridge_json(res, "account.get", nullptr, kBridgeTimeoutMs, &reply))
    return;
  Json account = json(reply);
  struct stat st {};
  const char *avatar = onion_cjson::string_item(account.get(), "avatar", "");
  serve_file(req, res, checked_path(avatar, Use::Avatar, &st));
}

void get_avatars(Request &req, Response &res) {
  if (!identity_allowed(req, res))
    return;
  cJSON *reply = nullptr;
  if (!bridge_json(res, "account.avatars", nullptr, kBridgeTimeoutMs, &reply))
    return;
  Json avatars = json(reply);
  cJSON *data = cJSON_CreateObject();
  const std::string chosen =
      onion_cjson::string_item(avatars.get(), "chosen", "");
  cJSON_AddStringToObject(
      data, "current",
      chosen.empty() ? kDefaultAvatar : base_name(chosen).c_str());
  cJSON *items = cJSON_AddArrayToObject(data, "items");
  cJSON *system_item = cJSON_CreateObject();
  cJSON_AddStringToObject(system_item, "id", kDefaultAvatar);
  cJSON_AddStringToObject(system_item, "name", "PS5 default");
  add_media_url(system_item, "url",
                onion_cjson::string_item(avatars.get(), "system", ""), Use::Avatar,
                std::string("/api/v1/console/account/avatars/") + kDefaultAvatar);
  cJSON_AddItemToArray(items, system_item);
  const cJSON *file = nullptr;
  cJSON_ArrayForEach(file, onion_cjson::item(avatars.get(), "files")) {
    if (!cJSON_IsString(file))
      continue;
    const std::string path = file->valuestring;
    const std::string name = base_name(path);
    cJSON *item = cJSON_CreateObject();
    cJSON_AddStringToObject(item, "id", name.c_str());
    cJSON_AddStringToObject(item, "name", name.c_str());
    add_media_url(item, "url", path.c_str(), Use::Avatar,
                  "/api/v1/console/account/avatars/" + rules::url_segment(name));
    const std::string ext = media_rules::extension(name);
    cJSON_AddBoolToObject(item, "animated", ext == ".gif" || ext == ".webp");
    cJSON_AddItemToArray(items, item);
  }
  ok(res, data);
}

void get_avatar_choice(Request &req, Response &res) {
  if (!identity_allowed(req, res))
    return;
  std::string id;
  if (!text_param(req, res, "id", &id, media_rules::kMaxNameLength))
    return;
  if (id != kDefaultAvatar) {
    const std::string folder = media_rules::find_kind("avatar")->folder;
    const std::string path = folder + "/" + id;
    serve_file(req, res, rules::allowed(path, Use::Avatar) ? path : std::string());
    return;
  }
  cJSON *reply = nullptr;
  if (!bridge_json(res, "account.get", nullptr, kBridgeTimeoutMs, &reply))
    return;
  Json account = json(reply);
  struct stat st {};
  const char *system_avatar =
      onion_cjson::string_item(account.get(), "system_avatar", "");
  serve_file(req, res, checked_path(system_avatar, Use::Avatar, &st));
}

bool valid_avatar_id(const char *raw) {
  const std::string id = raw;
  if (id.empty() || id.size() > media_rules::kMaxNameLength || id == "." ||
      id == "..")
    return false;
  for (const char c : id) {
    const unsigned char byte = static_cast<unsigned char>(c);
    if (byte < 0x20 || byte == 0x7F || c == '/' || c == '\\')
      return false;
  }
  return true;
}

void put_avatar(Request &req, Response &res) {
  if (req.device_trusted && !req.approved) {
    fail(res, 403, "approval_required", "Approve this device on your PS5 first.");
    return;
  }
  if (!identity_allowed(req, res))
    return;
  Json body = json_body(req, res);
  if (!body)
    return;
  const cJSON *id_node = onion_cjson::item(body.get(), "id");
  if (!cJSON_IsString(id_node) || !valid_avatar_id(id_node->valuestring)) {
    fail(res, 400, "invalid_value", "id must be \"default\" or an avatar file name.");
    return;
  }
  const std::string id = id_node->valuestring;
  cJSON *args = cJSON_CreateObject();
  cJSON_AddStringToObject(args, "name", id == kDefaultAvatar ? "" : id.c_str());
  cJSON_AddBoolToObject(args, "trusted", trusted(req));
  cJSON *reply = nullptr;
  if (!bridge_json(res, "account.set_avatar", args, kSetAvatarTimeoutMs, &reply))
    return;
  cJSON_Delete(reply);
  get_account(req, res);
}

}

void register_look() {
  route(Method::Get, "/api/v1/console/look", Authed, get_look);
  route(Method::Get, "/api/v1/console/look/background", Authed, get_background);
  route(Method::Get, "/api/v1/console/look/particles/{n}", Authed, get_particle);
  route(Method::Get, "/api/v1/console/account", Authed, get_account);
  route(Method::Get, "/api/v1/console/account/avatar", Authed, get_avatar);
  route(Method::Put, "/api/v1/console/account/avatar", Authed | Mutating, put_avatar);
  route(Method::Get, "/api/v1/console/account/avatars", Authed, get_avatars);
  route(Method::Get, "/api/v1/console/account/avatars/{id}", Authed,
        get_avatar_choice);
}

}
