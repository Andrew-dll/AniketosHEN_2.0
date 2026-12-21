#include "api_common.hpp"
#include "connect/payload_rules.hpp"
#include "payload_center/payload_center_store.hpp"

#include <aniketos/ipc_client.hpp>
#include <aniketos/notify.h>
#include <aniketos/payload_identity.h>
#include <aniketos/plugin_manager.hpp>
#include <aniketos/update_files.h>

extern "C" {
#include <sha256.h>
}

#include <array>
#include <atomic>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <memory>
#include <pthread.h>
#include <span>
#include <string>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>
#include <vector>

#include "common_utils.h"

namespace web::api {
namespace {

namespace rules = web::payload_rules;
namespace store = aniketos::payload_center;

constexpr uint64_t kFreeSpaceMargin = 64ull * 1024ull * 1024ull;
constexpr const char *kSendDir = "upload_send";

std::atomic<bool> uploading{false};

struct Upload {
  bool held = false;
  std::string temp;
  std::string sha256;
  uint64_t size = 0;
  Upload() = default;
  Upload(const Upload &) = delete;
  Upload &operator=(const Upload &) = delete;
  ~Upload() {
    if (!temp.empty())
      (void)unlink(temp.c_str());
    if (held)
      uploading = false;
  }
};

std::string header(const Request &req, const char *name) {
  const auto it = req.headers.find(name);
  return it == req.headers.end() ? std::string() : it->second;
}

bool replace_allowed(const Request &req) {
  const std::string replace = header(req, "x-replace");
  return replace == "1" || replace == "true";
}

bool enough_space(uint64_t size) {
  struct statvfs st {};
  if (statvfs(store::kPayloadDir, &st) != 0)
    return true;
  return static_cast<uint64_t>(st.f_bavail) * st.f_frsize >=
         size + kFreeSpaceMargin;
}

std::string hex(const uint8_t *digest) {
  static constexpr char kHex[] = "0123456789abcdef";
  std::string out(64, '0');
  for (size_t i = 0; i < 32; ++i) {
    out[i * 2] = kHex[digest[i] >> 4];
    out[i * 2 + 1] = kHex[digest[i] & 0x0f];
  }
  return out;
}

void fsync_directory(const std::string &directory) {
  const int fd = open(directory.c_str(), O_RDONLY | O_DIRECTORY);
  if (fd >= 0) {
    fsync(fd);
    close(fd);
  }
}

std::string send_dir() {
  return std::string(store::kTmpDir) + "/" + kSendDir;
}

void remove_stale_uploads() {
  const std::string send = send_dir();
  if (DIR *dir = opendir(send.c_str())) {
    while (const dirent *entry = readdir(dir))
      if (entry->d_name[0] != '.')
        (void)unlink((send + "/" + entry->d_name).c_str());
    closedir(dir);
  }
  DIR *dir = opendir(store::kTmpDir);
  if (!dir)
    return;
  while (const dirent *entry = readdir(dir))
    if (std::strncmp(entry->d_name, "upload_", 7) == 0)
      (void)unlink((std::string(store::kTmpDir) + "/" + entry->d_name).c_str());
  closedir(dir);
}

bool receive(Request &req, Response &res, int fd, std::string *sha256) {
  rules::TagScanner hen(ANIKETOS_HEN_VERSION_TAG_PREFIX);
  SHA256_CTX sha{};
  sha256_init(&sha);
  std::vector<uint8_t> buffer(64 * 1024);
  uint64_t received = 0;
  std::array<uint8_t, rules::kHeaderBytes> head{};
  size_t head_len = 0;
  bool checked = false;
  while (received < static_cast<uint64_t>(req.content_length)) {
    const uint64_t left = static_cast<uint64_t>(req.content_length) - received;
    const size_t want =
        left < buffer.size() ? static_cast<size_t>(left) : buffer.size();
    size_t got = 0;
    if (!read_body(req, buffer.data(), want, &got) || got == 0) {
      fail(res, 400, "incomplete", "The upload ended early.");
      return false;
    }
    for (size_t i = 0; i < got && head_len < head.size(); ++i)
      head[head_len++] = buffer[i];
    if (!checked && head_len == head.size()) {
      if (const char *error = rules::elf_header_error(head.data(), head_len)) {
        fail(res, 415, error, "Only x86-64 ELF64 files can be sent.");
        return false;
      }
      checked = true;
    }
    if (hen.feed(buffer.data(), got)) {
      fail(res, 422, "hen_copy",
           "This file is AniketosHEN itself; it updates through Update instead.");
      return false;
    }
    sha256_update(&sha, buffer.data(), got);
    for (size_t done = 0; done < got;) {
      const ssize_t written = write(fd, buffer.data() + done, got - done);
      if (written < 0 && errno == EINTR)
        continue;
      if (written <= 0) {
        fail(res, 500, "io", "The file could not be written.");
        return false;
      }
      done += static_cast<size_t>(written);
    }
    received += got;
  }
  uint8_t digest[32] = {};
  sha256_final(&sha, digest);
  *sha256 = hex(digest);
  return true;
}

bool receive_upload(Request &req, Response &res, uint64_t max_size,
                    Upload &upload) {
  if (req.content_length < static_cast<long long>(rules::kHeaderBytes)) {
    fail(res, 400, "invalid_size", "The file is too small to be an ELF.");
    return false;
  }
  if (static_cast<uint64_t>(req.content_length) > max_size) {
    fail(res, 413, "too_large",
         max_size == rules::kMaxModule
             ? "Plugin modules can be at most 16 MiB."
             : "Files can be at most 64 MiB.");
    return false;
  }
  if (uploading.exchange(true)) {
    fail(res, 409, "busy", "Another upload is running.");
    return false;
  }
  upload.held = true;
  if (!store::ensure_layout()) {
    fail(res, 500, "io", "The temporary folder could not be made.");
    return false;
  }
  remove_stale_uploads();
  if (!enough_space(static_cast<uint64_t>(req.content_length))) {
    fail(res, 507, "no_space", "Not enough free space on the console.");
    return false;
  }
  std::string pattern = std::string(store::kTmpDir) + "/upload_XXXXXX";
  const int fd = mkstemp(pattern.data());
  if (fd < 0) {
    fail(res, 500, "io", "No temporary file could be made.");
    return false;
  }
  upload.temp = pattern;
  const bool received = receive(req, res, fd, &upload.sha256);
  const bool synced = received && fsync(fd) == 0;
  if (close(fd) != 0 || !synced || chmod(upload.temp.c_str(), 0644) != 0) {
    if (received)
      fail(res, 500, "io", "The file could not be saved.");
    return false;
  }
  upload.size = static_cast<uint64_t>(req.content_length);
  return true;
}

bool commit(Response &res, Upload &upload, const std::string &target) {
  if (rename(upload.temp.c_str(), target.c_str()) != 0) {
    fail(res, 500, "io", "The file could not be saved.");
    return false;
  }
  upload.temp.clear();
  fsync_directory(target.substr(0, target.find_last_of('/')));
  return true;
}

bool target_free(const Request &req, Response &res, const std::string &target,
                 bool *exists) {
  struct stat st {};
  *exists = lstat(target.c_str(), &st) == 0;
  if (*exists && !replace_allowed(req)) {
    fail(res, 409, "exists", "A file with this name exists; send X-Replace: 1.");
    return false;
  }
  if (*exists && !S_ISREG(st.st_mode)) {
    fail(res, 409, "exists",
         "This name is taken by something that is not a file.");
    return false;
  }
  return true;
}

struct SendJob {
  Upload upload;
  std::string name;
  std::string key;
};

void *send_thread(void *arg) {
  std::unique_ptr<SendJob> job(static_cast<SendJob *>(arg));
  const bool launched =
      load_payload_with_key(job->upload.temp.c_str(), job->key.c_str());
  aniketos_notify(true,
                  launched ? "notify.payload.launched"
                           : "notify.payload.load_failed",
                  job->name.c_str(), job->key.c_str());
  cJSON *event = cJSON_CreateObject();
  cJSON_AddStringToObject(event, "name", job->name.c_str());
  cJSON_AddBoolToObject(event, "launched", launched);
  sse_broadcast("sent", onion_cjson::print_owned(event));
  return nullptr;
}

void send_payload(Request &req, Response &res, const std::string &name) {
  if (!may_start(name, res))
    return;
  auto job = std::make_unique<SendJob>();
  job->name = name;
  job->key = name.substr(0, name.size() - 4);
  if (!receive_upload(req, res, rules::kMaxUpload, job->upload))
    return;
  const std::string directory = send_dir();
  (void)mkdir(directory.c_str(), 0755);
  const std::string target = directory + "/" + name;
  if (!commit(res, job->upload, target))
    return;
  job->upload.temp = target;
  cJSON *data = cJSON_CreateObject();
  cJSON_AddStringToObject(data, "name", name.c_str());
  cJSON_AddNumberToObject(data, "size", static_cast<double>(job->upload.size));
  cJSON_AddStringToObject(data, "sha256", job->upload.sha256.c_str());
  cJSON_AddStringToObject(data, "state", "starting");
  pthread_t thread;
  if (pthread_create(&thread, nullptr, send_thread, job.get()) != 0) {
    cJSON_Delete(data);
    fail(res, 500, "thread_failed", "The launch could not be started.");
    return;
  }
  pthread_detach(thread);
  (void)job.release();
  ok(res, data, 202);
}

}

void upload_payload(Request &req, Response &res) {
  const std::string name = rules::upload_name(header(req, "x-filename"));
  if (name.empty()) {
    fail(res, 400, "invalid_name",
         "X-Filename must be a .elf name (not an elfldr or a p<16 hex> name).");
    return;
  }
  const auto save = req.query.find("save");
  if (save != req.query.end() && save->second == "0") {
    send_payload(req, res, name);
    return;
  }
  const std::string target = std::string(store::kPayloadDir) + "/" + name;
  bool exists = false;
  if (!target_free(req, res, target, &exists))
    return;
  Upload upload;
  if (!receive_upload(req, res, rules::kMaxUpload, upload) ||
      !commit(res, upload, target))
    return;
  (void)unlink(store::meta_path(target).c_str());
  char id[ANIKETOS_PAYLOAD_IDENTITY_SIZE] = {};
  (void)aniketos_payload_identity_from_path(target.c_str(), id, sizeof(id));
  changed("payloads");
  cJSON *data = payload_item(id);
  if (!data) {
    data = cJSON_CreateObject();
    cJSON_AddStringToObject(data, "id", id);
    cJSON_AddStringToObject(data, "name", name.c_str());
  }
  cJSON_AddStringToObject(data, "sha256", upload.sha256.c_str());
  cJSON_AddBoolToObject(data, "replaced", exists);
  ok(res, data, 201);
}

void upload_plugin(Request &req, Response &res) {
  const std::string raw = rules::decoded_file_name(header(req, "x-filename"));
  if (raw.size() < 5 || raw.size() > 128 ||
      aniketos::payload_catalog::ascii_lower(
          raw.substr(raw.size() - 4)) != ".elf") {
    fail(res, 400, "invalid_name", "X-Filename must be a .elf plugin.");
    return;
  }
  Upload upload;
  if (!receive_upload(req, res, aniketos::plugin::kDefaultMaxElfSize, upload))
    return;
  aniketos::plugin::Inspection inspection;
  {
    const int fd = open(upload.temp.c_str(), O_RDONLY);
    void *mapped = fd >= 0
                       ? mmap(nullptr, upload.size, PROT_READ, MAP_PRIVATE, fd, 0)
                       : MAP_FAILED;
    if (fd >= 0)
      close(fd);
    if (mapped == MAP_FAILED) {
      fail(res, 500, "io", "The file could not be read back.");
      return;
    }
    inspection = aniketos::plugin::inspect_elf(
        std::span<const uint8_t>(static_cast<const uint8_t *>(mapped),
                                 upload.size));
    munmap(mapped, upload.size);
  }
  if (!inspection) {
    fail(res, 415, "not_plugin",
         ("Not an AniketosHEN plugin: " + inspection.error).c_str());
    return;
  }
  const aniketos::plugin::Descriptor &descriptor = inspection.descriptor;
  const std::string target = std::string(aniketos::plugin::kInstallRoot) +
                             "/" + descriptor.plugin_id + ".elf";
  bool exists = false;
  if (!target_free(req, res, target, &exists))
    return;
  std::vector<PluginInventoryItem> installed;
  if (!exists && IPC_Client::getInstance(false).ListPlugins(installed))
    for (const auto &plugin : installed)
      if (plugin.plugin_id == descriptor.plugin_id) {
        fail(res, 409, "exists",
             "This plugin is installed under another file name; delete it first.");
        return;
      }
  (void)mkdir(aniketos::plugin::kInstallRoot, 0777);
  if (!commit(res, upload, target))
    return;
  changed("plugins");
  cJSON *data = cJSON_CreateObject();
  cJSON_AddStringToObject(data, "id", descriptor.plugin_id.c_str());
  cJSON_AddStringToObject(data, "name", descriptor.name.c_str());
  cJSON_AddStringToObject(data, "version", descriptor.version.c_str());
  cJSON_AddNumberToObject(data, "size", static_cast<double>(upload.size));
  cJSON_AddStringToObject(data, "sha256", upload.sha256.c_str());
  cJSON_AddBoolToObject(data, "replaced", exists);
  ok(res, data, 201);
}

void upload_sprx(Request &req, Response &res) {
  const std::string name = rules::module_name(header(req, "x-filename"));
  if (name.empty()) {
    fail(res, 400, "invalid_name",
         "X-Filename must be a .sprx, .prx or .elf file.");
    return;
  }
  const std::string title = rules::title_folder(header(req, "x-title-id"));
  if (title.empty()) {
    fail(res, 400, "invalid_title",
         "X-Title-Id must be all or a title id like PPSA01234.");
    return;
  }
  const std::string folder = std::string(kPluginFolders) + "/" + title;
  const std::string target = folder + "/" + name;
  bool exists = false;
  if (!target_free(req, res, target, &exists))
    return;
  Upload upload;
  if (!receive_upload(req, res, rules::module_max_size(name), upload))
    return;
  (void)mkdir(kPluginFolders, 0777);
  (void)mkdir(folder.c_str(), 0777);
  if (!commit(res, upload, target))
    return;
  changed("sprx");
  aniketos::pluginloader::Kind kind{};
  (void)aniketos::pluginloader::plugin_kind(name, &kind);
  const char *kind_name = kind == aniketos::pluginloader::Kind::Prx
                              ? "prx"
                              : kind == aniketos::pluginloader::Kind::Elf
                                    ? "elf"
                                    : "sprx";
  cJSON *data = cJSON_CreateObject();
  cJSON_AddStringToObject(data, "title", title.c_str());
  cJSON_AddStringToObject(data, "name", name.c_str());
  cJSON_AddStringToObject(data, "kind", kind_name);
  cJSON_AddNumberToObject(data, "size", static_cast<double>(upload.size));
  cJSON_AddStringToObject(data, "sha256", upload.sha256.c_str());
  cJSON_AddBoolToObject(data, "replaced", exists);
  ok(res, data, 201);
}

}
