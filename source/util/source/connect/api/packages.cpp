#include "api_common.hpp"
#include "connect/api.hpp"
#include "connect/bridge.hpp"
#include "connect/package_rules.hpp"

#include "cheats/sync/http_transport_ps5.hpp"
#include "pkg_meta.hpp"
#include "remote_apps.hpp"

#include <atomic>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <map>
#include <mutex>
#include <pthread.h>
#include <string>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>
#include <vector>

namespace web::api {
namespace {

namespace rules = web::package_rules;
using aniketos::cheats::sync::SyncStatus;

constexpr const char *kPackageDir = "/data/pkg";
constexpr size_t kMaxListed = 200;
constexpr int kInstallTimeoutMs = 20000;
constexpr const char *kDownloadTemp = ".download.part";

struct Found {
  std::string path;
  uint64_t size = 0;
  long long mtime = 0;
};

void collect(const std::string &folder, int depth, std::vector<Found> &out) {
  DIR *dir = opendir(folder.c_str());
  if (!dir)
    return;
  std::vector<std::string> folders;
  while (const dirent *entry = readdir(dir)) {
    if (out.size() >= kMaxListed)
      break;
    if (entry->d_name[0] == '.')
      continue;
    const std::string path = folder + "/" + entry->d_name;
    struct stat st {};
    if (stat(path.c_str(), &st) != 0)
      continue;
    if (S_ISREG(st.st_mode) && rules::ends_with_nocase(entry->d_name, ".pkg"))
      out.push_back({path, static_cast<uint64_t>(st.st_size),
                     static_cast<long long>(st.st_mtime)});
    else if (S_ISDIR(st.st_mode) && depth > 0)
      folders.push_back(path);
  }
  closedir(dir);
  for (const std::string &path : folders) {
    if (out.size() >= kMaxListed)
      break;
    collect(path, depth - 1, out);
  }
}

std::vector<Found> scan() {
  std::vector<Found> found;
  collect("/data", 0, found);
  collect(kPackageDir, 1, found);
  for (int drive = 0; drive < 8; ++drive)
    collect("/mnt/usb" + std::to_string(drive), 0, found);
  for (int drive = 0; drive < 2; ++drive)
    collect("/mnt/ext" + std::to_string(drive), 0, found);
  return found;
}

struct Meta {
  uint64_t size = 0;
  long long mtime = 0;
  std::string content_id;
  std::string title_id;
  remote_apps::Meta app;
  bool icon = false;
};

std::mutex cache_mu;
std::map<std::string, Meta> cache;

Meta read_meta(const Found &found) {
  Meta meta;
  meta.size = found.size;
  meta.mtime = found.mtime;
  const int fd = open(found.path.c_str(), O_RDONLY);
  if (fd < 0)
    return meta;
  const pkg_meta::ReadAt read = pkg_meta::fd_reader(fd);
  const pkg_meta::Table table = pkg_meta::read_table(read);
  meta.content_id = pkg_meta::content_id(table);
  if (!meta.content_id.empty())
    meta.title_id = meta.content_id.substr(7, 9);
  const std::vector<uint8_t> sfo =
      pkg_meta::entry(read, table, pkg_meta::kSfo, pkg_meta::kMaxMeta);
  if (Json sfo_json =
          json(remote_apps::sfo_json(std::string(sfo.begin(), sfo.end())))) {
    meta.app = remote_apps::meta_from_sfo(meta.title_id, sfo_json.get());
  } else {
    const std::vector<uint8_t> text =
        pkg_meta::entry(read, table, pkg_meta::kParamJson, pkg_meta::kMaxMeta);
    if (Json param_json =
            json(remote_apps::param_json(std::string(text.begin(), text.end()))))
      meta.app = remote_apps::meta_from_param(meta.title_id, param_json.get());
  }
  if (meta.app.platform.empty() && !table.rows.empty())
    meta.app.platform = table.ps5 ? "ps5" : "ps4";
  meta.icon = pkg_meta::has_entry(table, pkg_meta::kIcon);
  close(fd);
  return meta;
}

Meta meta_for(const Found &found) {
  {
    std::lock_guard<std::mutex> lock(cache_mu);
    const auto it = cache.find(found.path);
    if (it != cache.end() && it->second.size == found.size &&
        it->second.mtime == found.mtime)
      return it->second;
  }
  Meta meta = read_meta(found);
  std::lock_guard<std::mutex> lock(cache_mu);
  if (cache.size() > kMaxListed * 2)
    cache.clear();
  cache[found.path] = meta;
  return meta;
}

std::string file_name(const std::string &path) {
  const size_t slash = path.find_last_of('/');
  return slash == std::string::npos ? path : path.substr(slash + 1);
}

cJSON *item_json(const Found &found) {
  const Meta meta = meta_for(found);
  const std::string id = rules::file_id(found.path);
  const std::string name = file_name(found.path);
  const std::string title =
      meta.app.title.empty() ? name.substr(0, name.size() - 4) : meta.app.title;
  const size_t slash = found.path.find_last_of('/');
  const std::string folder =
      slash == std::string::npos ? std::string() : found.path.substr(0, slash);
  const std::string where = rules::location(found.path);
  cJSON *item = cJSON_CreateObject();
  cJSON_AddStringToObject(item, "id", id.c_str());
  cJSON_AddStringToObject(item, "name", name.c_str());
  cJSON_AddStringToObject(item, "title", title.c_str());
  cJSON_AddStringToObject(item, "title_id", meta.title_id.c_str());
  cJSON_AddStringToObject(item, "content_id", meta.content_id.c_str());
  cJSON_AddStringToObject(item, "version", meta.app.version.c_str());
  if (meta.app.platform.empty())
    cJSON_AddNullToObject(item, "platform");
  else
    cJSON_AddStringToObject(item, "platform", meta.app.platform.c_str());
  cJSON_AddStringToObject(item, "location", where.c_str());
  cJSON_AddStringToObject(item, "folder", folder.c_str());
  cJSON_AddNumberToObject(item, "size", static_cast<double>(found.size));
  cJSON_AddBoolToObject(item, "removable", where == "internal");
  if (meta.icon)
    cJSON_AddStringToObject(
        item, "icon", ("/api/v1/packages/" + id + "/icon").c_str());
  else
    cJSON_AddNullToObject(item, "icon");
  return item;
}

bool find_package(Response &res, const std::string &id, Found *out) {
  if (!rules::valid_file_id(id)) {
    fail(res, 400, "invalid_id", "Not a package id.");
    return false;
  }
  for (const Found &found : scan())
    if (rules::file_id(found.path) == id) {
      *out = found;
      return true;
    }
  fail(res, 404, "not_found", "No such package; reload the list.");
  return false;
}

void list_packages(Request &, Response &res) {
  cJSON *items = cJSON_CreateArray();
  for (const Found &found : scan())
    cJSON_AddItemToArray(items, item_json(found));
  cJSON *data = cJSON_CreateObject();
  cJSON_AddItemToObject(data, "items", items);
  struct statvfs st {};
  if (statvfs("/data", &st) == 0)
    cJSON_AddNumberToObject(
        data, "free_bytes",
        static_cast<double>(st.f_bavail) * static_cast<double>(st.f_frsize));
  ok(res, data);
}

void package_icon(Request &req, Response &res) {
  Found found;
  if (!find_package(res, req.params["id"], &found))
    return;
  std::vector<uint8_t> png;
  const int fd = open(found.path.c_str(), O_RDONLY);
  if (fd >= 0) {
    const pkg_meta::ReadAt read = pkg_meta::fd_reader(fd);
    png = pkg_meta::entry(read, pkg_meta::read_table(read), pkg_meta::kIcon,
                          pkg_meta::kMaxIcon);
    close(fd);
  }
  if (!pkg_meta::is_png(png)) {
    fail(res, 404, "not_found", "This package has no icon.");
    return;
  }
  res.content_type = "image/png";
  res.body.assign(png.begin(), png.end());
  res.headers.emplace_back("Cache-Control", "private, max-age=3600");
}

void install_event(const std::string &id, const std::string &name,
                   const char *state, const char *error = nullptr) {
  cJSON *event = cJSON_CreateObject();
  cJSON_AddStringToObject(event, "id", id.c_str());
  cJSON_AddStringToObject(event, "name", name.c_str());
  cJSON_AddStringToObject(event, "state", state);
  if (error)
    cJSON_AddStringToObject(event, "error", error);
  sse_broadcast("install", onion_cjson::print_owned(event));
}

bool run_install(const std::string &path, int *result, std::string *error) {
  cJSON *args = cJSON_CreateObject();
  cJSON_AddStringToObject(args, "path", rules::shellui_path(path).c_str());
  std::string reply;
  if (!bridge_call("packages.install", onion_cjson::print_owned(args), reply,
                   kInstallTimeoutMs)) {
    *error = reply;
    return false;
  }
  onion_cjson::Root root(reply);
  const cJSON *code = onion_cjson::item(root.get(), "result");
  if (!cJSON_IsNumber(code)) {
    *error = "bad_reply";
    return false;
  }
  *result = code->valueint;
  return true;
}

void install(Request &req, Response &res) {
  Json body = json_body(req, res);
  if (!body)
    return;
  Found found;
  if (!find_package(res, onion_cjson::string_item(body.get(), "id", ""), &found))
    return;
  int result = 0;
  std::string error;
  if (!run_install(found.path, &result, &error)) {
    bridge_fail(res, error);
    return;
  }
  if (result == -1) {
    fail(res, 503, "installer_unavailable",
         "The console's installer could not be reached.");
    return;
  }
  if (result != 0) {
    char message[96];
    std::snprintf(message, sizeof(message),
                  "The console refused the package (error 0x%08X).",
                  static_cast<unsigned>(result));
    fail(res, 422, "install_failed", message);
    return;
  }
  cJSON *data = item_json(found);
  cJSON_AddStringToObject(data, "state", "started");
  install_event(rules::file_id(found.path), file_name(found.path), "started");
  ok(res, data, 202);
}

std::atomic<bool> large_upload{false};

bool enough_space(const std::string &folder, uint64_t size) {
  struct statvfs st {};
  if (statvfs(folder.c_str(), &st) != 0)
    return true;
  return static_cast<uint64_t>(st.f_bavail) * st.f_frsize >=
         size + rules::kFreeSpaceMargin;
}

std::string header(const Request &req, const char *name) {
  const auto it = req.headers.find(name);
  return it == req.headers.end() ? std::string() : it->second;
}

void remove_stale(const std::string &folder, const char *prefix) {
  DIR *dir = opendir(folder.c_str());
  if (!dir)
    return;
  const size_t prefix_length = std::strlen(prefix);
  while (const dirent *entry = readdir(dir))
    if (std::strncmp(entry->d_name, prefix, prefix_length) == 0)
      (void)unlink((folder + "/" + entry->d_name).c_str());
  closedir(dir);
}

bool write_all(int fd, const uint8_t *data, size_t size) {
  for (size_t done = 0; done < size;) {
    const ssize_t written = write(fd, data + done, size - done);
    if (written < 0 && errno == EINTR)
      continue;
    if (written <= 0)
      return false;
    done += static_cast<size_t>(written);
  }
  return true;
}

void upload(Request &req, Response &res) {
  const std::string name = rules::package_name(header(req, "x-filename"));
  if (name.empty()) {
    fail(res, 400, "invalid_name", "X-Filename must be a .pkg file name.");
    return;
  }
  if (!make_folders(kPackageDir)) {
    fail(res, 500, "io", "The folder /data/pkg could not be made.");
    return;
  }
  bool replaced = false;
  if (!receive_large_file(req, res, kPackageDir, name, pkg_meta::has_magic,
                          &replaced))
    return;
  changed("packages");
  const std::string path = std::string(kPackageDir) + "/" + name;
  struct stat st {};
  (void)stat(path.c_str(), &st);
  cJSON *data = item_json({path, static_cast<uint64_t>(st.st_size),
                           static_cast<long long>(st.st_mtime)});
  cJSON_AddBoolToObject(data, "replaced", replaced);
  ok(res, data, 201);
}

void delete_package(Request &req, Response &res) {
  Found found;
  if (!find_package(res, req.params["id"], &found))
    return;
  if (rules::location(found.path) != "internal") {
    fail(res, 409, "not_removable",
         "Packages on external drives are not deleted.");
    return;
  }
  if (unlink(found.path.c_str()) != 0) {
    fail(res, 500, "io", "The file could not be deleted.");
    return;
  }
  changed("packages");
  ok(res, nullptr);
}

struct Download {
  std::mutex mu;
  uint32_t id = 0;
  bool running = false;
  std::string state = "idle";
  std::string url;
  std::string name;
  std::string package_id;
  std::string error;
  uint64_t received = 0;
  uint64_t total = 0;
  bool install = true;
  std::atomic<bool> cancel{false};
  bool no_space = false;
  bool space_checked = false;
} download;

cJSON *download_json() {
  cJSON *object = cJSON_CreateObject();
  cJSON_AddNumberToObject(object, "task", download.id);
  cJSON_AddStringToObject(object, "state", download.state.c_str());
  cJSON_AddStringToObject(object, "name", download.name.c_str());
  cJSON_AddNumberToObject(object, "received",
                          static_cast<double>(download.received));
  if (download.total)
    cJSON_AddNumberToObject(object, "total",
                            static_cast<double>(download.total));
  else
    cJSON_AddNullToObject(object, "total");
  if (!download.package_id.empty())
    cJSON_AddStringToObject(object, "id", download.package_id.c_str());
  if (!download.error.empty())
    cJSON_AddStringToObject(object, "error", download.error.c_str());
  return object;
}

void download_event() {
  std::string text;
  {
    std::lock_guard<std::mutex> lock(download.mu);
    text = onion_cjson::print_owned(download_json());
  }
  sse_broadcast("install", text);
}

void set_state(const char *state, const std::string &error = {}) {
  {
    std::lock_guard<std::mutex> lock(download.mu);
    download.state = state;
    download.error = error;
    if (std::strcmp(state, "downloading") != 0 &&
        std::strcmp(state, "installing") != 0)
      download.running = false;
  }
  download_event();
}

void on_progress(size_t received, size_t total, void *) {
  {
    std::lock_guard<std::mutex> lock(download.mu);
    download.received = received;
    download.total = total;
  }
  if (total && !download.space_checked) {
    download.space_checked = true;
    if (!enough_space(kPackageDir, total)) {
      download.no_space = true;
      download.cancel = true;
    }
  }
  download_event();
}

bool should_cancel(void *) { return download.cancel.load(); }

std::string free_target(const std::string &name) {
  const std::string stem = name.substr(0, name.size() - 4);
  for (int n = 1; n < 100; ++n) {
    const std::string path =
        std::string(kPackageDir) + "/" +
        (n == 1 ? name : stem + "-" + std::to_string(n) + ".pkg");
    struct stat st {};
    if (lstat(path.c_str(), &st) != 0)
      return path;
  }
  return {};
}

void *download_thread(void *) {
  std::string url;
  std::string name;
  bool install_after = true;
  {
    std::lock_guard<std::mutex> lock(download.mu);
    url = download.url;
    name = download.name;
    install_after = download.install;
  }
  download.no_space = false;
  download.space_checked = false;
  const std::string temp = std::string(kPackageDir) + "/" + kDownloadTemp;
  const int fd = open(temp.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
  if (fd < 0) {
    set_state("failed", "io");
    return nullptr;
  }
  uint8_t head[4] = {};
  uint64_t written = 0;
  aniketos::cheats::sync::HttpRequest request;
  request.url = url.c_str();
  request.timeout_ms = 0;
  request.on_progress = on_progress;
  request.should_cancel = should_cancel;
  aniketos::cheats::sync::Ps5HttpTransport transport;
  SyncStatus status = transport.perform(request, [&](const void *data, size_t size) {
    const auto *bytes = static_cast<const uint8_t *>(data);
    for (size_t i = 0; i < size && written + i < sizeof(head); ++i)
      head[written + i] = bytes[i];
    if (written < sizeof(head) && written + size >= sizeof(head) &&
        !pkg_meta::has_magic(head, sizeof(head)))
      return SyncStatus::Rejected;
    if (!write_all(fd, bytes, size))
      return errno == ENOSPC ? SyncStatus::NoSpace : SyncStatus::Io;
    written += size;
    return SyncStatus::Ok;
  });
  if (status == SyncStatus::Ok && written < sizeof(head))
    status = SyncStatus::Rejected;
  if (status == SyncStatus::Ok && fsync(fd) != 0)
    status = SyncStatus::Io;
  close(fd);
  const std::string target =
      status == SyncStatus::Ok ? free_target(name) : std::string();
  if (status != SyncStatus::Ok || target.empty() ||
      rename(temp.c_str(), target.c_str()) != 0) {
    (void)unlink(temp.c_str());
    const bool cancelled = status == SyncStatus::Cancelled && !download.no_space;
    std::string error;
    if (download.no_space)
      error = "no_space";
    else if (status == SyncStatus::Rejected)
      error = "not_pkg";
    else if (cancelled)
      error = "";
    else if (status == SyncStatus::Ok)
      error = "io";
    else
      error = aniketos::cheats::sync::sync_status_name(status);
    set_state(cancelled ? "cancelled" : "failed", error);
    return nullptr;
  }
  changed("packages");
  {
    std::lock_guard<std::mutex> lock(download.mu);
    download.name = file_name(target);
    download.package_id = rules::file_id(target);
    download.received = written;
  }
  if (!install_after) {
    set_state("downloaded");
    return nullptr;
  }
  set_state("installing");
  int result = 0;
  std::string error;
  if (!run_install(target, &result, &error)) {
    set_state("failed", error);
  } else if (result != 0) {
    char code[32];
    std::snprintf(code, sizeof(code), "0x%08X", static_cast<unsigned>(result));
    set_state("failed", result == -1 ? "installer_unavailable" : code);
  } else {
    set_state("started");
  }
  return nullptr;
}

void install_url(Request &req, Response &res) {
  Json body = json_body(req, res);
  if (!body)
    return;
  const std::string url = onion_cjson::string_item(body.get(), "url", "");
  if (!rules::url_allowed(url)) {
    fail(res, 400, "invalid_url",
         "Send {\"url\": \"https://...\"} (http or https).");
    return;
  }
  if (!make_folders(kPackageDir)) {
    fail(res, 500, "io", "The folder /data/pkg could not be made.");
    return;
  }
  cJSON *data = nullptr;
  {
    std::lock_guard<std::mutex> lock(download.mu);
    if (download.running) {
      fail(res, 409, "busy", "Another download runs; cancel it or wait.");
      return;
    }
    download.running = true;
    ++download.id;
    download.state = "downloading";
    download.url = url;
    download.name = rules::url_package_name(url);
    download.package_id.clear();
    download.error.clear();
    download.received = 0;
    download.total = 0;
    download.install = onion_cjson::bool_item(body.get(), "install", true);
    download.cancel = false;
    data = download_json();
  }
  download_event();
  pthread_t thread;
  if (pthread_create(&thread, nullptr, download_thread, nullptr) != 0) {
    cJSON_Delete(data);
    set_state("failed", "thread_failed");
    fail(res, 500, "thread_failed", "The download could not be started.");
    return;
  }
  pthread_detach(thread);
  ok(res, data, 202);
}

void task_status(Request &req, Response &res) {
  std::lock_guard<std::mutex> lock(download.mu);
  uint32_t id = 0;
  if (!task_param(req, res, download.id, &id))
    return;
  ok(res, download_json());
}

void task_cancel(Request &req, Response &res) {
  std::lock_guard<std::mutex> lock(download.mu);
  uint32_t id = 0;
  if (!task_param(req, res, download.id, &id))
    return;
  if (download.state != "downloading") {
    fail(res, 409, "not_running", "The download is not running.");
    return;
  }
  download.cancel = true;
  ok(res, download_json(), 202);
}

}

bool make_folders(const std::string &path) {
  for (size_t at = 1; at != std::string::npos;) {
    at = path.find('/', at + 1);
    const std::string part = path.substr(0, at);
    if (mkdir(part.c_str(), 0777) != 0 && errno != EEXIST)
      return false;
  }
  struct stat st {};
  return stat(path.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}

bool receive_large_file(Request &req, Response &res, const std::string &folder,
                        const std::string &name,
                        bool (*head_ok)(const uint8_t *, size_t),
                        bool *replaced, const char *bad_head) {
  const std::string target = folder + "/" + name;
  struct stat st {};
  *replaced = lstat(target.c_str(), &st) == 0;
  const std::string replace = header(req, "x-replace");
  if (*replaced && replace != "1" && replace != "true") {
    fail(res, 409, "exists", "A file with this name exists; send X-Replace: 1.");
    return false;
  }
  if (*replaced && !S_ISREG(st.st_mode)) {
    fail(res, 409, "exists",
         "This name is taken by something that is not a file.");
    return false;
  }
  if (req.content_length < 4) {
    fail(res, 400, "invalid_size", "The file is too small.");
    return false;
  }
  if (large_upload.exchange(true)) {
    fail(res, 409, "busy", "Another upload is running.");
    return false;
  }
  struct Slot {
    std::string temp;
    ~Slot() {
      if (!temp.empty())
        (void)unlink(temp.c_str());
      large_upload = false;
    }
  } slot;
  remove_stale(folder, ".upload-");
  const uint64_t size = static_cast<uint64_t>(req.content_length);
  if (!enough_space(folder, size)) {
    fail(res, 507, "no_space",
         "Not enough free space on the console (1 GiB stays free).");
    return false;
  }
  slot.temp = folder + "/.upload-" + name + ".part";
  const int fd = open(slot.temp.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
  if (fd < 0) {
    slot.temp.clear();
    fail(res, 500, "io", "No temporary file could be made.");
    return false;
  }
  std::vector<uint8_t> buffer(1024 * 1024);
  uint64_t received = 0;
  bool good = true;
  while (good && received < size) {
    size_t filled = 0;
    while (filled < buffer.size() && received + filled < size) {
      const uint64_t left = size - received - filled;
      const size_t want = left < buffer.size() - filled
                              ? static_cast<size_t>(left)
                              : buffer.size() - filled;
      size_t got = 0;
      if (!read_body(req, buffer.data() + filled, want, &got) || got == 0) {
        fail(res, 400, "incomplete", "The upload ended early.");
        good = false;
        break;
      }
      filled += got;
    }
    if (!good)
      break;
    if (received == 0 && head_ok &&
        (filled < 4 || !head_ok(buffer.data(), filled))) {
      if (bad_head)
        fail(res, 415, "bad_type", bad_head);
      else
        fail(res, 415, "not_pkg", "This is not a PS4 or PS5 package.");
      good = false;
      break;
    }
    if (!write_all(fd, buffer.data(), filled)) {
      if (errno == ENOSPC)
        fail(res, 507, "no_space", "The console ran out of space.");
      else
        fail(res, 500, "io", "The file could not be written.");
      good = false;
      break;
    }
    received += filled;
  }
  const bool synced = good && fsync(fd) == 0;
  close(fd);
  if (!good)
    return false;
  if (!synced || rename(slot.temp.c_str(), target.c_str()) != 0) {
    fail(res, 500, "io", "The file could not be saved.");
    return false;
  }
  slot.temp.clear();
  return true;
}

void register_packages() {
  constexpr unsigned kDanger = Authed | Mutating | Dangerous;
  remove_stale(kPackageDir, ".upload-");
  (void)unlink((std::string(kPackageDir) + "/" + kDownloadTemp).c_str());
  route(Method::Get, "/api/v1/packages", Authed, list_packages);
  route(Method::Get, "/api/v1/packages/{id}/icon", Authed, package_icon);
  route(Method::Post, "/api/v1/packages/upload", kDanger | Streamed | Large,
        upload);
  route(Method::Post, "/api/v1/packages/install", kDanger, install);
  route(Method::Post, "/api/v1/packages/install-url", kDanger, install_url);
  route(Method::Get, "/api/v1/packages/tasks/{id}", Authed, task_status);
  route(Method::Delete, "/api/v1/packages/tasks/{id}", Authed | Mutating,
        task_cancel);
  route(Method::Delete, "/api/v1/packages/{id}", kDanger, delete_package);
}

}
