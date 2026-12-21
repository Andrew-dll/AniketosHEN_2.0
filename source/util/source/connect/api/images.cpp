#include "api_common.hpp"
#include "connect/api.hpp"
#include "connect/package_rules.hpp"

#include "remote_apps.hpp"

#include <aniketos/proc_query.h>

#include <cstdint>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <set>
#include <string>
#include <sys/mount.h>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

namespace web::api {
namespace {

namespace rules = web::package_rules;

constexpr const char *kSmpConfigPath = "/data/shadowmount/config.ini";
constexpr size_t kMaxConfigSize = 64 * 1024;
constexpr size_t kMaxListedImages = 500;
constexpr size_t kMaxParamSize = 256 * 1024;

std::string read_limited_file(const std::string &path, size_t limit) {
  const int fd = open(path.c_str(), O_RDONLY);
  if (fd < 0)
    return {};
  std::string text;
  char buffer[4096];
  while (text.size() <= limit) {
    const ssize_t count = read(fd, buffer, sizeof(buffer));
    if (count <= 0)
      break;
    text.append(buffer, static_cast<size_t>(count));
  }
  close(fd);
  return text.size() <= limit ? text : std::string();
}

rules::SmpConfig load_config() {
  return rules::smp_config(read_limited_file(kSmpConfigPath, kMaxConfigSize));
}

struct Image {
  std::string path;
  uint64_t size = 0;
};

void walk_images(const std::string &folder, unsigned remaining_depth, bool is_root,
                 std::set<std::string> &seen, std::vector<Image> &images) {
  if (remaining_depth == 0)
    return;
  DIR *dir = opendir(folder.c_str());
  if (!dir)
    return;
  std::vector<std::string> subfolders;
  while (const dirent *entry = readdir(dir)) {
    if (entry->d_name[0] == '.' || images.size() >= kMaxListedImages ||
        (is_root && std::strcmp(entry->d_name, "backports") == 0))
      continue;
    const std::string path = folder + "/" + entry->d_name;
    struct stat st {};
    if (stat(path.c_str(), &st) != 0)
      continue;
    if (S_ISREG(st.st_mode) && *rules::image_type(entry->d_name)) {
      if (seen.insert(path).second)
        images.push_back({path, static_cast<uint64_t>(st.st_size)});
    } else if (S_ISDIR(st.st_mode)) {
      subfolders.push_back(path);
    }
  }
  closedir(dir);
  for (const std::string &subfolder : subfolders)
    walk_images(subfolder, remaining_depth - 1, false, seen, images);
}

std::vector<Image> scan_images(const rules::SmpConfig &config) {
  std::set<std::string> seen;
  std::vector<Image> images;
  for (const std::string &root : config.roots)
    walk_images(root, config.depth, true, seen, images);
  return images;
}

bool is_mounted(const std::string &mount_point) {
  struct statfs st {};
  return statfs(mount_point.c_str(), &st) == 0 &&
         std::strcmp(st.f_mntonname, mount_point.c_str()) == 0;
}

cJSON *image_json(const Image &image) {
  const size_t slash = image.path.rfind('/');
  const bool has_slash = slash != std::string::npos;
  const std::string name = has_slash ? image.path.substr(slash + 1) : image.path;
  const std::string folder = has_slash ? image.path.substr(0, slash) : image.path;
  const std::string id = rules::file_id(image.path);
  const std::string location = rules::location(image.path);
  cJSON *out = cJSON_CreateObject();
  cJSON_AddStringToObject(out, "id", id.c_str());
  cJSON_AddStringToObject(out, "name", name.c_str());
  cJSON_AddStringToObject(out, "type", rules::image_type(name));
  cJSON_AddStringToObject(out, "location", location.c_str());
  cJSON_AddStringToObject(out, "folder", folder.c_str());
  cJSON_AddNumberToObject(out, "size", static_cast<double>(image.size));
  const std::string mount_point = rules::smp_mount_point(image.path);
  const bool mounted = is_mounted(mount_point);
  cJSON_AddBoolToObject(out, "mounted", mounted);
  if (!mounted)
    return out;
  cJSON_AddStringToObject(out, "mount_path", mount_point.c_str());
  Json param = json(remote_apps::param_json(
      read_limited_file(mount_point + "/sce_sys/param.json", kMaxParamSize)));
  if (param) {
    const std::string title_id = onion_cjson::string_item(param.get(), "titleId", "");
    const remote_apps::Meta meta = remote_apps::meta_from_param(title_id, param.get());
    cJSON_AddStringToObject(out, "title", meta.title.c_str());
    cJSON_AddStringToObject(out, "title_id", title_id.c_str());
    cJSON_AddStringToObject(out, "version", meta.version.c_str());
  }
  return out;
}

bool find_image(Response &res, const std::string &id, Image *image_out) {
  if (!rules::valid_file_id(id)) {
    fail(res, 400, "invalid_id", "Not an image id.");
    return false;
  }
  for (const Image &image : scan_images(load_config())) {
    if (rules::file_id(image.path) == id) {
      *image_out = image;
      return true;
    }
  }
  fail(res, 404, "not_found", "No such image; reload the list.");
  return false;
}

void list_images(Request &, Response &res) {
  const rules::SmpConfig config = load_config();
  cJSON *items = cJSON_CreateArray();
  for (const Image &image : scan_images(config))
    cJSON_AddItemToArray(items, image_json(image));
  cJSON *data = cJSON_CreateObject();
  cJSON_AddItemToObject(data, "items", items);
  cJSON_AddBoolToObject(data, "shadowmount_running",
                        aniketos_find_pid_substr("shadowmount") > 0);
  cJSON_AddNumberToObject(data, "scan_depth", config.depth);
  const std::string upload_folder = rules::smp_upload_root(config);
  cJSON_AddStringToObject(data, "upload_folder", upload_folder.c_str());
  ok(res, data);
}

void upload(Request &req, Response &res) {
  const auto header = req.headers.find("x-filename");
  const std::string raw_name =
      header == req.headers.end() ? std::string() : header->second;
  const std::string name = rules::image_name(raw_name);
  if (name.empty()) {
    fail(res, 400, "invalid_name",
         "X-Filename must be a .ffpkg, .exfat or .ffpfs file name.");
    return;
  }
  const rules::SmpConfig config = load_config();
  const std::string folder = rules::smp_upload_root(config);
  if (!make_folders(folder)) {
    fail(res, 500, "io", "The images folder could not be made.");
    return;
  }
  bool replaced = false;
  if (!receive_large_file(req, res, folder, name, nullptr, &replaced))
    return;
  const std::string path = folder + "/" + name;
  struct stat st {};
  if (stat(path.c_str(), &st) != 0) {
    fail(res, 500, "io", "The uploaded image could not be read.");
    return;
  }
  changed("images");
  cJSON *data = image_json({path, static_cast<uint64_t>(st.st_size)});
  cJSON_AddBoolToObject(data, "replaced", replaced);
  bool scanned = false;
  for (const std::string &root : config.roots) {
    if (root == folder) {
      scanned = true;
      break;
    }
  }
  cJSON_AddBoolToObject(data, "scanned", scanned);
  ok(res, data, 201);
}

void delete_image(Request &req, Response &res) {
  const auto id_param = req.params.find("id");
  const std::string id = id_param == req.params.end() ? std::string() : id_param->second;
  Image image;
  if (!find_image(res, id, &image))
    return;
  const auto force_param = req.query.find("force");
  const bool force = force_param != req.query.end() && force_param->second == "1";
  if (is_mounted(rules::smp_mount_point(image.path)) && !force) {
    fail(res, 409, "mounted",
         "ShadowMountPlus has this image mounted; close its game and send ?force=1.");
    return;
  }
  if (unlink(image.path.c_str()) != 0) {
    fail(res, 500, "io", "The file could not be deleted.");
    return;
  }
  changed("images");
  ok(res, nullptr);
}

}

void register_images() {
  constexpr unsigned kDanger = Authed | Mutating | Dangerous;
  route(Method::Get, "/api/v1/images", Authed, list_images);
  route(Method::Post, "/api/v1/images/upload", kDanger | Streamed | Large, upload);
  route(Method::Delete, "/api/v1/images/{id}", kDanger, delete_image);
}

}
