#include "api_common.hpp"
#include "connect/api.hpp"
#include "connect/payload_rules.hpp"
#include "payload_center/payload_center_install.hpp"
#include "payload_center/payload_center_store.hpp"

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <mutex>
#include <pthread.h>
#include <set>
#include <string>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

#include <aniketos/distribution.h>
#include <aniketos/elf_name.h>
#include <aniketos/ipc_client.hpp>
#include <aniketos/notify.h>
#include <aniketos/payload.h>
#include <aniketos/payload_config.h>
#include <aniketos/proc_query.h>
#include <aniketos/update_files.h>

#include "common_utils.h"

extern "C" int sceKernelGetProcessName(int pid, char *name);
extern "C" int sceKernelMprotect(void *addr, size_t len, int prot);

namespace web::api {

namespace {

namespace rules = web::payload_rules;

const char *const kDirs[] = {
    "/mnt/usb0/" ANIKETOS_DIST_DIR_NAME "/payloads",
    "/mnt/usb1/" ANIKETOS_DIST_DIR_NAME "/payloads",
    "/mnt/usb2/" ANIKETOS_DIST_DIR_NAME "/payloads",
    "/mnt/usb3/" ANIKETOS_DIST_DIR_NAME "/payloads",
    "/mnt/usb0/onionhen/payloads",
    "/mnt/usb0/" ANIKETOS_DIST_LEGACY_DIR_NAME "/payloads",
    "/mnt/usb1/onionhen/payloads",
    "/mnt/usb1/" ANIKETOS_DIST_LEGACY_DIR_NAME "/payloads",
    "/mnt/usb2/onionhen/payloads",
    "/mnt/usb2/" ANIKETOS_DIST_LEGACY_DIR_NAME "/payloads",
    "/mnt/usb3/onionhen/payloads",
    "/mnt/usb3/" ANIKETOS_DIST_LEGACY_DIR_NAME "/payloads",
    ANIKETOS_DIST_USER_DATA_ROOT "/payloads",
    ANIKETOS_DIST_DATA_ROOT "/payloads",
};
constexpr const char *kInternal = ANIKETOS_DIST_DATA_ROOT "/payloads/";

struct Payloads {
  std::mutex files;
  std::mutex start_lock;
  std::set<std::string> starting;
};

Payloads payloads;

struct Payload {
  std::string id;
  std::string path;
  std::string name;
  uint64_t size = 0;
  bool autostart = false;
  AniketosPayloadConfig config{};
};

bool internal(const Payload &payload) {
  return payload.path.rfind(kInternal, 0) == 0;
}

std::string location(const Payload &payload) {
  if (internal(payload))
    return "internal";
  return payload.path.size() > 9 ? payload.path.substr(5, 4) : "usb";
}

std::vector<Payload> scan() {
  std::vector<Payload> list;
  std::vector<std::pair<dev_t, ino_t>> seen;
  for (const char *directory : kDirs) {
    DIR *dir = opendir(directory);
    if (!dir)
      continue;
    struct stat directory_stat {};
    if (fstat(dirfd(dir), &directory_stat) == 0) {
      const auto key =
          std::make_pair(directory_stat.st_dev, directory_stat.st_ino);
      if (std::find(seen.begin(), seen.end(), key) != seen.end()) {
        closedir(dir);
        continue;
      }
      seen.push_back(key);
    }
    while (const dirent *entry = readdir(dir)) {
      const size_t name_length = std::strlen(entry->d_name);
      if (!aniketos_elf_name_has_suffix(entry->d_name, name_length) ||
          aniketos_elf_name_stem_n(entry->d_name, name_length) == 0)
        continue;
      const std::string path = std::string(directory) + "/" + entry->d_name;
      struct stat st {};
      if (stat(path.c_str(), &st) != 0 || !S_ISREG(st.st_mode))
        continue;
      Payload payload;
      char canonical[ANIKETOS_PAYLOAD_PATH_SIZE] = {};
      char id[ANIKETOS_PAYLOAD_IDENTITY_SIZE] = {};
      if (!aniketos_payload_canonical_path(path.c_str(), canonical,
                                           sizeof(canonical)) ||
          !aniketos_payload_identity_from_path(path.c_str(), id, sizeof(id)))
        continue;
      payload.path = canonical;
      if (internal(payload) &&
          rules::valid_id(std::string(entry->d_name, name_length - 4)))
        continue;
      payload.id = id;
      if (std::any_of(list.begin(), list.end(), [&](const Payload &other) {
            return other.id == payload.id;
          }))
        continue;
      payload.name = entry->d_name;
      payload.size = static_cast<uint64_t>(st.st_size);
      payload.autostart = access((path + ".auto_start").c_str(), F_OK) == 0;
      (void)aniketos_payload_config_load(path.c_str(), &payload.config);
      list.push_back(std::move(payload));
    }
    closedir(dir);
  }
  std::sort(list.begin(), list.end(), [](const Payload &a, const Payload &b) {
    return aniketos_payload_compare(a.config.priority, a.path.c_str(),
                                    b.config.priority, b.path.c_str()) < 0;
  });
  return list;
}

bool find(const Request &req, Response &res, Payload *out,
          std::vector<Payload> *all = nullptr) {
  const auto it = req.params.find("id");
  const std::string id = it == req.params.end() ? std::string() : it->second;
  if (!rules::valid_id(id)) {
    fail(res, 400, "invalid_id",
         "A payload id is p followed by 16 hex digits.");
    return false;
  }
  std::vector<Payload> list = scan();
  for (const Payload &payload : list)
    if (payload.id == id) {
      *out = payload;
      if (all)
        *all = std::move(list);
      return true;
    }
  fail(res, 404, "not_found", "No such payload.");
  return false;
}

bool starting(const std::string &id) {
  std::lock_guard<std::mutex> lock(payloads.start_lock);
  return payloads.starting.count(id) != 0;
}

bool save_order(const std::vector<std::string> &ids,
                const std::vector<Payload> &all) {
  bool saved = true;
  for (size_t i = 0; i < ids.size(); ++i)
    for (const Payload &payload : all)
      if (payload.id == ids[i]) {
        AniketosPayloadConfig config = payload.config;
        config.priority = rules::priority_for_rank(i);
        saved =
            aniketos_payload_config_save(payload.path.c_str(), &config) && saved;
      }
  return saved;
}

std::vector<std::string> enabled_ids(const std::vector<Payload> &all) {
  std::vector<std::string> ids;
  for (const Payload &payload : all)
    if (payload.autostart)
      ids.push_back(payload.id);
  return ids;
}

cJSON *payload_json(const Payload &payload) {
  cJSON *item = cJSON_CreateObject();
  cJSON_AddStringToObject(item, "id", payload.id.c_str());
  cJSON_AddStringToObject(item, "name", payload.name.c_str());
  cJSON_AddStringToObject(item, "location", location(payload).c_str());
  cJSON_AddNumberToObject(item, "size", static_cast<double>(payload.size));
  cJSON_AddBoolToObject(item, "running",
                        aniketos_payload_running(payload.id.c_str()));
  cJSON_AddBoolToObject(item, "starting", starting(payload.id));
  cJSON_AddBoolToObject(item, "autostart", payload.autostart);
  cJSON_AddNumberToObject(item, "priority", payload.config.priority);
  cJSON_AddNumberToObject(item, "delay", payload.config.delay_seconds);
  cJSON_AddBoolToObject(item, "removable", internal(payload));
  aniketos::payload_center::ItemMeta meta;
  if (internal(payload) &&
      aniketos::payload_center::read_meta(payload.path, &meta)) {
    cJSON *catalog = cJSON_AddObjectToObject(item, "catalog");
    cJSON_AddStringToObject(catalog, "name", meta.name.c_str());
    cJSON_AddStringToObject(catalog, "version", meta.item_version.c_str());
    cJSON_AddStringToObject(catalog, "source", meta.source_name.c_str());
  } else {
    cJSON_AddNullToObject(item, "catalog");
  }
  return item;
}

void list_payloads(Request &, Response &res) {
  cJSON *data = cJSON_CreateObject();
  cJSON_AddBoolToObject(data, "autostart_enabled",
                        g_settings.snapshot().payload_autostart_enabled);
  cJSON *items = cJSON_AddArrayToObject(data, "items");
  for (const Payload &payload : scan())
    cJSON_AddItemToArray(items, payload_json(payload));
  ok(res, data);
}

void get_payload(Request &req, Response &res) {
  Payload payload;
  if (find(req, res, &payload))
    ok(res, payload_json(payload));
}

bool kstuff_running() {
  static char probe[100];
  return sceKernelMprotect(probe, sizeof(probe), 0x7) == 0;
}

bool hen_copy(const std::string &path) {
  rules::TagScanner tag(ANIKETOS_HEN_VERSION_TAG_PREFIX);
  const int fd = open(path.c_str(), O_RDONLY);
  if (fd < 0)
    return false;
  std::vector<char> buffer(64 * 1024);
  while (!tag.found()) {
    const ssize_t count = read(fd, buffer.data(), buffer.size());
    if (count < 0 && errno == EINTR)
      continue;
    if (count <= 0)
      break;
    tag.feed(buffer.data(), static_cast<size_t>(count));
  }
  close(fd);
  return tag.found();
}

struct LaunchJob {
  std::string id;
  std::string path;
};

void *launch_thread(void *arg) {
  LaunchJob *job = static_cast<LaunchJob *>(arg);
  const bool launched =
      load_payload_with_key(job->path.c_str(), job->id.c_str());
  aniketos_notify(true,
                  launched ? "notify.payload.launched"
                           : "notify.payload.load_failed",
                  job->path.c_str(), job->id.c_str());
  {
    std::lock_guard<std::mutex> lock(payloads.start_lock);
    payloads.starting.erase(job->id);
  }
  changed("payloads");
  delete job;
  return nullptr;
}

void run_payload(Request &req, Response &res) {
  Payload payload;
  if (!find(req, res, &payload))
    return;
  if (aniketos_payload_running(payload.id.c_str())) {
    ok(res, payload_json(payload));
    return;
  }
  if (!may_start(payload.name, res))
    return;
  if (hen_copy(payload.path)) {
    fail(res, 409, "hen_copy", "This file is a copy of AniketosHEN.");
    return;
  }
  {
    std::lock_guard<std::mutex> lock(payloads.start_lock);
    if (!payloads.starting.insert(payload.id).second) {
      fail(res, 409, "starting", "This payload is already starting.");
      return;
    }
  }
  auto *job = new LaunchJob{payload.id, payload.path};
  pthread_t thread;
  if (pthread_create(&thread, nullptr, launch_thread, job) != 0) {
    {
      std::lock_guard<std::mutex> lock(payloads.start_lock);
      payloads.starting.erase(payload.id);
    }
    delete job;
    fail(res, 500, "thread_failed", "The launch could not be started.");
    return;
  }
  pthread_detach(thread);
  changed("payloads");
  ok(res, payload_json(payload), 202);
}

bool stop(const Payload &payload) {
  if (!aniketos_payload_running(payload.id.c_str()))
    return false;
  char pid_path[256];
  aniketos_payload_pid_path(pid_path, sizeof(pid_path), payload.id.c_str());
  const pid_t pid = aniketos_payload_read_pid_file(pid_path);
  char process_name[32] = {};
  if (pid <= 1 || sceKernelGetProcessName(static_cast<int>(pid), process_name) < 0) {
    unlink(pid_path);
    return false;
  }
  IPC_Client::getInstance(false).ForceKillPID(static_cast<int>(pid));
  unlink(pid_path);
  aniketos_notify(true, "notify.process.killed", payload.name.c_str());
  return true;
}

void stop_payload(Request &req, Response &res) {
  Payload payload;
  if (!find(req, res, &payload))
    return;
  if (!stop(payload)) {
    fail(res, 409, "not_running", "This payload is not running.");
    return;
  }
  changed("payloads");
  ok(res, payload_json(payload));
}

void patch_payload(Request &req, Response &res) {
  Json body = json_body(req, res);
  if (!body)
    return;
  const cJSON *autostart = onion_cjson::item(body.get(), "autostart");
  const cJSON *priority = onion_cjson::item(body.get(), "priority");
  const cJSON *delay = onion_cjson::item(body.get(), "delay");
  if ((!autostart && !priority && !delay) ||
      (autostart && !cJSON_IsBool(autostart)) ||
      (priority &&
       (!cJSON_IsNumber(priority) || priority->valuedouble < 0 ||
        priority->valuedouble > ANIKETOS_PAYLOAD_PRIORITY_MAX ||
        priority->valuedouble != priority->valueint)) ||
      (delay &&
       (!cJSON_IsNumber(delay) || delay->valuedouble != delay->valueint ||
        !rules::valid_delay(delay->valueint)))) {
    fail(res, 400, "invalid_value",
         "Send autostart (bool), priority (0-999) and/or delay (0-300 s).");
    return;
  }
  if (cJSON_IsTrue(autostart) && !require_trusted(req, res))
    return;
  std::lock_guard<std::mutex> lock(payloads.files);
  Payload payload;
  std::vector<Payload> all;
  if (!find(req, res, &payload, &all))
    return;
  bool saved = true;
  if (priority || delay) {
    AniketosPayloadConfig config = payload.config;
    if (priority)
      config.priority = priority->valueint;
    if (delay)
      config.delay_seconds = delay->valueint;
    saved = aniketos_payload_config_save(payload.path.c_str(), &config);
  }
  if (saved && autostart) {
    const std::string marker = payload.path + ".auto_start";
    if (!cJSON_IsTrue(autostart)) {
      saved = unlink(marker.c_str()) == 0 || errno == ENOENT;
    } else if (!payload.autostart) {
      std::vector<Payload> fresh = scan();
      saved = save_order(rules::order_with(enabled_ids(fresh), payload.id),
                         fresh);
      if (saved) {
        const int fd =
            open(marker.c_str(), O_CREAT | O_WRONLY | O_TRUNC, 0666);
        if (fd >= 0)
          close(fd);
        else
          saved = false;
      }
    }
  }
  if (!saved) {
    fail(res, 500, "io", "The payload settings could not be saved.");
    return;
  }
  changed("payloads");
  list_payloads(req, res);
}

void put_order(Request &req, Response &res) {
  Json body = json_body(req, res);
  if (!body)
    return;
  const cJSON *array = onion_cjson::item(body.get(), "ids");
  if (!cJSON_IsArray(array)) {
    fail(res, 400, "invalid_order",
         "ids must name every autostart payload exactly once.");
    return;
  }
  std::vector<std::string> ids;
  const cJSON *entry = nullptr;
  bool valid = true;
  cJSON_ArrayForEach(entry, array) {
    if (!cJSON_IsString(entry) || !rules::valid_id(entry->valuestring)) {
      valid = false;
      break;
    }
    ids.push_back(entry->valuestring);
  }
  if (!valid) {
    fail(res, 400, "invalid_order",
         "ids must name every autostart payload exactly once.");
    return;
  }
  std::lock_guard<std::mutex> lock(payloads.files);
  const std::vector<Payload> all = scan();
  if (!rules::valid_order(ids, enabled_ids(all))) {
    fail(res, 400, "invalid_order",
         "ids must name every autostart payload exactly once.");
    return;
  }
  if (!save_order(ids, all)) {
    fail(res, 500, "io", "The order could not be saved.");
    return;
  }
  changed("payloads");
  list_payloads(req, res);
}

void delete_payload(Request &req, Response &res) {
  std::lock_guard<std::mutex> lock(payloads.files);
  Payload payload;
  if (!find(req, res, &payload))
    return;
  if (!internal(payload)) {
    fail(res, 409, "not_removable",
         "Payloads on a USB drive are not deleted; turn autostart off instead.");
    return;
  }
  if (starting(payload.id)) {
    fail(res, 409, "starting", "This payload is starting; try again shortly.");
    return;
  }
  stop(payload);
  const auto removed =
      aniketos::payload_center::remove_payload_by_identity(payload.id);
  if (!removed.ok) {
    fail(res, 500, "io", "The payload could not be deleted.");
    return;
  }
  changed("payloads");
  cJSON *data = cJSON_CreateObject();
  cJSON_AddStringToObject(data, "id", payload.id.c_str());
  ok(res, data);
}

}

bool may_start(const std::string &name, Response &res) {
  if (strncasecmp(name.c_str(), "kstuff", 6) == 0 && kstuff_running()) {
    fail(res, 409, "kstuff_running", "kstuff is already running.");
    return false;
  }
  if (strncasecmp(name.c_str(), "shadowmount", 11) == 0 &&
      aniketos_find_pid_substr("shadowmount") > 0) {
    fail(res, 409, "already_running", "ShadowMountPlus is already running.");
    return false;
  }
  return true;
}

cJSON *payload_item(const std::string &id) {
  for (const Payload &payload : scan())
    if (payload.id == id)
      return payload_json(payload);
  return nullptr;
}

void register_payloads() {
  constexpr unsigned kDanger = Authed | Mutating | Dangerous;
  route(Method::Get, "/api/v1/payloads", Authed, list_payloads);
  route(Method::Post, "/api/v1/payloads", kDanger | Streamed, upload_payload);
  route(Method::Put, "/api/v1/payloads/order", Authed | Mutating, put_order);
  route(Method::Get, "/api/v1/payloads/{id}", Authed, get_payload);
  route(Method::Patch, "/api/v1/payloads/{id}", Authed | Mutating,
        patch_payload);
  route(Method::Delete, "/api/v1/payloads/{id}", kDanger, delete_payload);
  route(Method::Post, "/api/v1/payloads/{id}/run", kDanger, run_payload);
  route(Method::Post, "/api/v1/payloads/{id}/stop", kDanger, stop_payload);
}

}
