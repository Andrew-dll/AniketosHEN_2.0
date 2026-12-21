#include "api_common.hpp"
#include "connect/bridge.hpp"
#include "connect/media_rules.hpp"
#include "util_platform.h"

#include <cstdlib>
#include <string>
#include <sys/stat.h>
#include <unistd.h>

namespace web::api {
namespace {

namespace rules = web::media_rules;

constexpr off_t kMaxFontPreview = 16 * 1024 * 1024;

std::string header(const Request &req, const char *name) {
  const auto it = req.headers.find(name);
  return it == req.headers.end() ? std::string() : it->second;
}

bool replace_allowed(const Request &req) {
  const std::string replace = header(req, "x-replace");
  return replace == "1" || replace == "true";
}

std::string icon_sibling(const rules::Kind &kind, const std::string &name,
                         const char *ext) {
  const std::string current_ext = rules::extension(name);
  if (current_ext == ext)
    return {};
  const std::string path = std::string(kind.folder) + "/" +
                           name.substr(0, name.size() - current_ext.size()) + ext;
  struct stat st {};
  if (lstat(path.c_str(), &st) != 0 || !S_ISREG(st.st_mode))
    return {};
  return path;
}

void upload(Request &req, Response &res) {
  std::string kind_name;
  if (!text_param(req, res, "kind", &kind_name, 16))
    return;
  const rules::Kind *kind = rules::find_kind(kind_name);
  if (!kind) {
    fail(res, 404, "not_found", "Unknown kind of file.");
    return;
  }
  const bool icon = kind == rules::find_kind("icon");
  std::string raw = header(req, "x-filename");
  const auto title = req.query.find("title");
  if (icon && title != req.query.end())
    raw = title->second + rules::extension(payload_rules::decoded_file_name(raw));
  const std::string name = rules::file_name(*kind, raw);
  if (name.empty()) {
    fail(res, 400, "invalid_name",
         icon ? "Pick the game (?title=PPSA01234) and send a .gif, .webp, .png or .jpg."
              : "This file type does not go in this folder.");
    return;
  }
  if (static_cast<uint64_t>(req.content_length) > kind->max_size) {
    fail(res, 413, "too_large", "The file is larger than this folder takes.");
    return;
  }
  bool sibling = false;
  if (icon)
    for (const char *ext : kind->exts)
      if (ext && !icon_sibling(*kind, name, ext).empty()) {
        sibling = true;
        break;
      }
  if (sibling && !replace_allowed(req)) {
    fail(res, 409, "exists", "This game has a picture already; send X-Replace: 1.");
    return;
  }
  if (!make_folders(kind->folder)) {
    fail(res, 500, "io", "The folder could not be made.");
    return;
  }
  bool replaced = false;
  if (!receive_large_file(req, res, kind->folder, name,
                          rules::head_check(rules::extension(name)), &replaced,
                          "The file's contents do not match its type."))
    return;
  if (icon)
    for (const char *ext : kind->exts) {
      if (!ext)
        continue;
      const std::string other = icon_sibling(*kind, name, ext);
      if (!other.empty() && unlink(other.c_str()) == 0)
        replaced = true;
    }
  std::string ignored;
  (void)bridge_call("shellmenu.rescan",
                    std::string("{\"kind\":\"") + kind->name + "\"}", ignored, 3000);
  changed("shellmenu");
  cJSON *data = cJSON_CreateObject();
  cJSON_AddStringToObject(data, "kind", kind->name);
  cJSON_AddStringToObject(data, "name", name.c_str());
  cJSON_AddStringToObject(data, "folder", kind->folder);
  cJSON_AddNumberToObject(data, "size", static_cast<double>(req.content_length));
  cJSON_AddBoolToObject(data, "replaced", replaced);
  ok(res, data, 201);
}

void get_font(Request &req, Response &res) {
  std::string name;
  if (!text_param(req, res, "name", &name, rules::kMaxNameLength))
    return;
  if (!rules::font_preview_name(name)) {
    fail(res, 400, "invalid_name", "Not a font file name.");
    return;
  }
  const std::string path =
      std::string(rules::find_kind("font")->folder) + "/" + name;
  struct stat st {};
  if (stat(path.c_str(), &st) != 0 || !S_ISREG(st.st_mode)) {
    fail(res, 404, "not_found", "No such font.");
    return;
  }
  if (st.st_size > kMaxFontPreview) {
    fail(res, 413, "too_large", "This font is too large to preview.");
    return;
  }
  char *buffer = nullptr;
  size_t size = 0;
  if (util_file_read_alloc(path.c_str(), &buffer, &size,
                           static_cast<size_t>(kMaxFontPreview)) < 0) {
    fail(res, 500, "io", "The font could not be read.");
    return;
  }
  res.body.assign(buffer, size);
  std::free(buffer);
  res.content_type = rules::extension(name) == ".otf" ? "font/otf" : "font/ttf";
  res.headers.emplace_back("Cache-Control", "private, max-age=3600");
}

}

void decorate_media_rows(cJSON *page) {
  cJSON *rows = onion_cjson::item(page, "rows");
  cJSON *row = nullptr;
  cJSON_ArrayForEach(row, rows) {
    const cJSON *type = onion_cjson::item(row, "type");
    const cJSON *value = onion_cjson::item(row, "value");
    if (!cJSON_IsString(type) || std::string(type->valuestring) != "value" ||
        !cJSON_IsString(value))
      continue;
    std::string folder(value->valuestring);
    const size_t details = folder.find(" \xC2\xB7 ");
    if (details != std::string::npos)
      folder.resize(details);
    const rules::Kind *kind = rules::kind_for_folder(folder);
    if (!kind)
      continue;
    cJSON *upload_item = cJSON_AddObjectToObject(row, "upload");
    cJSON_AddStringToObject(upload_item, "kind", kind->name);
    cJSON_AddStringToObject(upload_item, "folder", kind->folder);
    cJSON *exts = cJSON_AddArrayToObject(upload_item, "exts");
    for (const char *ext : kind->exts)
      if (ext)
        cJSON_AddItemToArray(exts, cJSON_CreateString(ext + 1));
    cJSON_AddNumberToObject(upload_item, "max",
                            static_cast<double>(kind->max_size));
  }
}

void register_shellmenu_media() {
  route(Method::Post, "/api/v1/shellmenu/media/{kind}",
        Authed | Mutating | Dangerous | Streamed | Large, upload);
  route(Method::Get, "/api/v1/shellmenu/fonts/{name}", Authed, get_font);
}

}
