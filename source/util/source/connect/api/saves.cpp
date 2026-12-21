#include "api_common.hpp"
#include "connect/api.hpp"
#include "connect/saves_archive.hpp"
#include "remote_apps.hpp"
#include "remote_saves.hpp"

#include <aniketos/distribution.h>
#include <aniketos/version.h>

extern "C" {
#include <sha256.h>
int sceUserServiceGetLoginUserIdList(int32_t *list);
int sceUserServiceGetUserName(int user_id, char *name, size_t size);
}

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <dirent.h>
#include <fcntl.h>
#include <memory>
#include <mutex>
#include <pthread.h>
#include <string>
#include <string_view>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/sysctl.h>
#include <unistd.h>
#include <utility>
#include <vector>

namespace web::api {
namespace {

namespace save_rules = remote_saves;

constexpr const char *kRoot = ANIKETOS_DIST_DATA_ROOT "/saves";
constexpr const char *kHome = "/user/home";
constexpr uint64_t kMaxUploadBytes = save_rules::kMaxTotal + (1ull << 20);

struct SaveFile {
  std::string name;
  uint64_t size = 0;
  time_t mtime = 0;
};

std::string save_directory(const std::string &user, const std::string &title, bool *ps4) {
  struct stat st {};
  for (const bool is_ps4 : {false, true}) {
    const std::string dir = std::string(kHome) + "/" + user +
                            (is_ps4 ? "/savedata/" : "/savedata_prospero/") + title;
    if (lstat(dir.c_str(), &st) == 0 && S_ISDIR(st.st_mode)) {
      *ps4 = is_ps4;
      return dir;
    }
  }
  return {};
}

std::vector<SaveFile> list_save_files(const std::string &dir, bool ps4) {
  std::vector<SaveFile> files;
  DIR *handle = opendir(dir.c_str());
  if (!handle)
    return files;
  while (const dirent *entry = readdir(handle)) {
    if (save_rules::file_kind(entry->d_name, ps4) == save_rules::Kind::None)
      continue;
    struct stat st {};
    if (lstat((dir + "/" + entry->d_name).c_str(), &st) == 0 && S_ISREG(st.st_mode))
      files.push_back({entry->d_name, static_cast<uint64_t>(st.st_size), st.st_mtime});
  }
  closedir(handle);
  std::sort(files.begin(), files.end(),
            [](const SaveFile &a, const SaveFile &b) { return a.name < b.name; });
  return files;
}

std::vector<std::string> list_directory_names(const std::string &dir,
                                              bool (*valid_name)(std::string_view)) {
  std::vector<std::string> names;
  DIR *handle = opendir(dir.c_str());
  if (!handle)
    return names;
  while (const dirent *entry = readdir(handle)) {
    if (valid_name(entry->d_name))
      names.emplace_back(entry->d_name);
  }
  closedir(handle);
  std::sort(names.begin(), names.end());
  return names;
}

std::vector<std::string> list_users() {
  return list_directory_names(kHome, save_rules::valid_user);
}

bool read_small_file(const std::string &path, size_t max, std::string *out) {
  const int fd = open(path.c_str(), O_RDONLY);
  if (fd < 0)
    return false;
  std::string buffer(max, '\0');
  const ssize_t bytes = read(fd, buffer.data(), max);
  close(fd);
  if (bytes <= 0)
    return false;
  buffer.resize(static_cast<size_t>(bytes));
  *out = std::move(buffer);
  return true;
}

Json read_slot_param(const std::string &user, const std::string &title,
                     const std::string &slot) {
  std::string text;
  const std::string path = std::string(kHome) + "/" + user + "/savedata_prospero_meta/user/" +
                           title + "/sce_bu_" + slot + ".sfo";
  return json(read_small_file(path, 64 * 1024, &text) ? remote_apps::sfo_json(text) : nullptr);
}

std::string title_name(const std::string &title, const cJSON *any_param) {
  remote_apps::Meta meta{};
  if (title_meta(title, &meta) && !meta.title.empty())
    return meta.title;
  const char *main_title = onion_cjson::string_item(any_param, "MAINTITLE", "");
  return main_title[0] ? main_title : title;
}

std::string console_tag() {
  static const std::string tag = [] {
    unsigned char psid[16] = {};
    size_t size = sizeof(psid);
    if (sysctlbyname("machdep.openpsid", psid, &size, nullptr, 0) != 0 ||
        size != sizeof(psid))
      return std::string();
    SHA256_CTX ctx;
    sha256_init(&ctx);
    static const char kSalt[] = "aniketos-save:";
    sha256_update(&ctx, reinterpret_cast<const uint8_t *>(kSalt), sizeof(kSalt) - 1);
    sha256_update(&ctx, psid, sizeof(psid));
    uint8_t digest[32];
    sha256_final(&ctx, digest);
    char hex[17];
    for (int i = 0; i < 8; ++i)
      std::snprintf(hex + i * 2, 3, "%02x", digest[i]);
    return std::string(hex, 16);
  }();
  return tag;
}

uint64_t available_bytes(const char *path) {
  struct statvfs stats {};
  return statvfs(path, &stats) == 0
             ? static_cast<uint64_t>(stats.f_bavail) * stats.f_frsize
             : 0;
}

std::string backup_zip_path(const std::string &stamp, const std::string &user,
                            const std::string &title) {
  return std::string(kRoot) + "/" + stamp + "/" + user + "/" + title + ".zip";
}

void remove_backup(const std::string &path) {
  (void)unlink(path.c_str());
  std::string dir = path.substr(0, path.rfind('/'));
  for (int removed = 0; removed < 2 && rmdir(dir.c_str()) == 0; ++removed)
    dir = dir.substr(0, dir.rfind('/'));
}

struct BackupTask {
  std::string user;
  std::string title;
  uint64_t size = 0;
};

struct SaveJob {
  std::mutex mutex;
  bool running = false;
  unsigned id = 0;
  std::string kind;
  std::string state = "idle";
  std::string error;
  std::string user;
  std::string title;
  std::string stamp;
  std::string auto_backup;
  uint64_t done = 0;
  uint64_t total = 0;
  uint64_t base = 0;
  size_t titles_done = 0;
  size_t titles_total = 0;
  std::vector<std::string> made;
  std::vector<std::string> skipped;
  time_t sent = 0;
  std::string restore_zip;
  bool restore_ps4 = false;
};

SaveJob save_job;

cJSON *save_job_json() {
  cJSON *data = cJSON_CreateObject();
  cJSON_AddNumberToObject(data, "job", save_job.id);
  cJSON_AddStringToObject(data, "kind", save_job.kind.c_str());
  cJSON_AddStringToObject(data, "state", save_job.state.c_str());
  cJSON_AddBoolToObject(data, "finished", !save_job.running);
  cJSON_AddNumberToObject(data, "done", static_cast<double>(save_job.done));
  cJSON_AddNumberToObject(data, "total", static_cast<double>(save_job.total));
  cJSON_AddNumberToObject(data, "titles_done", static_cast<double>(save_job.titles_done));
  cJSON_AddNumberToObject(data, "titles_total", static_cast<double>(save_job.titles_total));
  cJSON_AddStringToObject(data, "user", save_job.user.c_str());
  cJSON_AddStringToObject(data, "title_id", save_job.title.c_str());
  cJSON_AddStringToObject(data, "stamp", save_job.stamp.c_str());
  if (!save_job.error.empty())
    cJSON_AddStringToObject(data, "error", save_job.error.c_str());
  if (!save_job.auto_backup.empty())
    cJSON_AddStringToObject(data, "auto_backup", save_job.auto_backup.c_str());
  cJSON *made = cJSON_AddArrayToObject(data, "made");
  for (const std::string &entry : save_job.made)
    cJSON_AddItemToArray(made, cJSON_CreateString(entry.c_str()));
  cJSON *skipped = cJSON_AddArrayToObject(data, "skipped");
  for (const std::string &entry : save_job.skipped)
    cJSON_AddItemToArray(skipped, cJSON_CreateString(entry.c_str()));
  return data;
}

void broadcast_job(bool force) {
  std::string text;
  {
    std::lock_guard<std::mutex> lock(save_job.mutex);
    const time_t now = time(nullptr);
    if (!force && now == save_job.sent)
      return;
    save_job.sent = now;
    text = onion_cjson::print_owned(save_job_json());
  }
  sse_broadcast("saves", text);
}

void report_progress(uint64_t done, void *) {
  {
    std::lock_guard<std::mutex> lock(save_job.mutex);
    save_job.done = save_job.base + done;
  }
  broadcast_job(false);
}

void finish_job(const std::string &error) {
  {
    std::lock_guard<std::mutex> lock(save_job.mutex);
    save_job.running = false;
    save_job.state = error.empty() ? "ok" : "error";
    save_job.error = error;
  }
  broadcast_job(true);
  changed("saves");
}

std::string build_manifest(const std::string &user, const std::string &title, bool ps4,
                           const std::string &name, size_t file_count, uint64_t bytes) {
  cJSON *manifest = cJSON_CreateObject();
  cJSON_AddNumberToObject(manifest, "format", 1);
  cJSON_AddStringToObject(manifest, "title_id", title.c_str());
  cJSON_AddStringToObject(manifest, "name", name.c_str());
  cJSON_AddStringToObject(manifest, "platform", ps4 ? "ps4" : "ps5");
  cJSON_AddStringToObject(manifest, "user", user.c_str());
  cJSON_AddStringToObject(manifest, "console", console_tag().c_str());
  cJSON_AddNumberToObject(manifest, "created", static_cast<double>(time(nullptr)));
  cJSON_AddNumberToObject(manifest, "files", static_cast<double>(file_count));
  cJSON_AddNumberToObject(manifest, "bytes", static_cast<double>(bytes));
  cJSON_AddStringToObject(manifest, "made_by", "AniketosHEN " ANIKETOSHEN_VERSION);
  return onion_cjson::print_owned(manifest);
}

std::string backup_title(const std::string &stamp, const std::string &user,
                         const std::string &title) {
  bool ps4 = false;
  const std::string dir = save_directory(user, title, &ps4);
  const std::vector<SaveFile> files =
      dir.empty() ? std::vector<SaveFile>() : list_save_files(dir, ps4);
  if (files.empty())
    return "This user has no save of " + title + ".";
  uint64_t bytes = 0;
  std::vector<std::string> names;
  names.reserve(files.size());
  for (const SaveFile &file : files) {
    bytes += file.size;
    names.push_back(file.name);
  }
  if (available_bytes("/data") < bytes + save_rules::kFreeMargin)
    return "Not enough free space on the console for the backup.";
  const std::string folder = std::string(kRoot) + "/" + stamp + "/" + user;
  if (!make_folders(folder))
    return "The backup folder could not be made.";
  Json param = json(nullptr);
  for (const SaveFile &file : files) {
    std::string slot;
    if (!ps4 && save_rules::file_kind(file.name, false, &slot) == save_rules::Kind::Image &&
        (param = read_slot_param(user, title, slot)))
      break;
  }
  const std::string manifest =
      build_manifest(user, title, ps4, title_name(title, param.get()), names.size(), bytes);
  std::string error;
  const std::string zip_file = folder + "/" + title + ".zip";
  if (!saves::write_zip(zip_file, dir, title, names, manifest, report_progress, nullptr, &error)) {
    remove_backup(zip_file);
    return error.empty() ? "The backup file could not be made." : error;
  }
  return {};
}

void *backup_worker(void *arg) {
  std::unique_ptr<std::vector<BackupTask>> tasks(static_cast<std::vector<BackupTask> *>(arg));
  std::string stamp;
  {
    std::lock_guard<std::mutex> lock(save_job.mutex);
    stamp = save_job.stamp;
  }
  const std::string running = running_title();
  std::string error;
  for (const BackupTask &task : *tasks) {
    {
      std::lock_guard<std::mutex> lock(save_job.mutex);
      save_job.user = task.user;
      save_job.title = task.title;
    }
    if (task.title == running) {
      std::lock_guard<std::mutex> lock(save_job.mutex);
      save_job.skipped.push_back(task.user + "/" + task.title);
      save_job.total -= task.size;
      ++save_job.titles_done;
      continue;
    }
    broadcast_job(true);
    error = backup_title(stamp, task.user, task.title);
    if (!error.empty())
      break;
    std::lock_guard<std::mutex> lock(save_job.mutex);
    save_job.made.push_back(stamp + "/" + task.user + "/" + task.title);
    ++save_job.titles_done;
    save_job.base = save_job.done;
  }
  finish_job(error);
  return nullptr;
}

std::string restore_run(const std::string &zip, const std::string &user,
                        const std::string &title, bool ps4) {
  const std::string stamp = save_rules::make_stamp(time(nullptr), "-auto");
  std::string error = backup_title(stamp, user, title);
  if (!error.empty())
    return "Nothing changed: the current save could not be backed up first (" + error + ")";
  const std::string auto_id = stamp + "/" + user + "/" + title;
  {
    std::lock_guard<std::mutex> lock(save_job.mutex);
    save_job.auto_backup = auto_id;
    save_job.base = save_job.done;
  }
  bool found_ps4 = false;
  const std::string dir = save_directory(user, title, &found_ps4);
  if (dir.empty() || found_ps4 != ps4)
    return "Nothing changed: the game's save folder is gone.";
  const std::string temp = dir.substr(0, dir.rfind('/')) + "/.aniketos-restore-" + title;
  for (const SaveFile &file : list_save_files(temp, true))
    (void)unlink((temp + "/" + file.name).c_str());
  (void)rmdir(temp.c_str());
  if (mkdir(temp.c_str(), 0700) != 0)
    return "Nothing changed: no room to unpack the backup next to the save.";
  std::vector<std::string> names;
  const bool unpacked =
      saves::extract_zip(zip, title, ps4, temp, report_progress, nullptr, &names, &error);
  if (unpacked && running_title() == title)
    error = "The game started; nothing was changed.";
  if (!unpacked || !error.empty()) {
    for (const std::string &name : names)
      (void)unlink((temp + "/" + name).c_str());
    (void)rmdir(temp.c_str());
    return unpacked ? error : "Nothing changed: " + error;
  }
  struct stat owner {};
  (void)stat(dir.c_str(), &owner);
  size_t moved = 0;
  for (const std::string &name : names) {
    const std::string from = temp + "/" + name;
    const std::string to = dir + "/" + name;
    (void)chmod(from.c_str(), 0600);
    (void)chown(from.c_str(), owner.st_uid, owner.st_gid);
    if (rename(from.c_str(), to.c_str()) != 0)
      break;
    ++moved;
  }
  for (const std::string &name : names)
    (void)unlink((temp + "/" + name).c_str());
  (void)rmdir(temp.c_str());
  if (moved != names.size())
    return "Only part of the backup went in. Restore the automatic backup " + auto_id +
           " to go back to the save from before.";
  return {};
}

void *restore_worker(void *) {
  std::string zip;
  std::string user;
  std::string title;
  bool ps4 = false;
  {
    std::lock_guard<std::mutex> lock(save_job.mutex);
    zip = save_job.restore_zip;
    user = save_job.user;
    title = save_job.title;
    ps4 = save_job.restore_ps4;
  }
  finish_job(restore_run(zip, user, title, ps4));
  return nullptr;
}

bool begin_save_job(Response &res, const char *kind, uint64_t total, size_t title_count,
                    const std::string &stamp) {
  std::lock_guard<std::mutex> lock(save_job.mutex);
  if (save_job.running) {
    fail(res, 409, "busy", "Another save backup or restore is running.");
    return false;
  }
  save_job.running = true;
  ++save_job.id;
  save_job.kind = kind;
  save_job.state = "running";
  save_job.error.clear();
  save_job.user.clear();
  save_job.title.clear();
  save_job.auto_backup.clear();
  save_job.made.clear();
  save_job.skipped.clear();
  save_job.done = 0;
  save_job.base = 0;
  save_job.total = total;
  save_job.titles_done = 0;
  save_job.titles_total = title_count;
  save_job.stamp = stamp;
  save_job.sent = 0;
  save_job.restore_zip.clear();
  save_job.restore_ps4 = false;
  return true;
}

bool spawn_worker(Response &res, void *(*worker)(void *), void *arg) {
  pthread_t thread;
  if (pthread_create(&thread, nullptr, worker, arg) != 0) {
    finish_job("No worker thread could be started.");
    fail(res, 500, "thread", "No worker thread could be started.");
    return false;
  }
  pthread_detach(thread);
  return true;
}

bool user_param(const Request &req, Response &res, std::string *user) {
  if (!text_param(req, res, "user", user, 16))
    return false;
  struct stat st {};
  if (save_rules::valid_user(*user) && stat((std::string(kHome) + "/" + *user).c_str(), &st) == 0)
    return true;
  fail(res, 404, "no_user", "There is no such user on this console.");
  return false;
}

bool title_param(const Request &req, Response &res, std::string *title) {
  if (!text_param(req, res, "title", title, 16))
    return false;
  if (remote_apps::valid_title_id(*title))
    return true;
  fail(res, 400, "invalid_id", "A title id looks like PPSA01234 or CUSA01234.");
  return false;
}

bool backup_param(const Request &req, Response &res, std::string *stamp, std::string *user,
                  std::string *title, std::string *path) {
  if (!text_param(req, res, "stamp", stamp, 32) || !text_param(req, res, "user", user, 16) ||
      !title_param(req, res, title))
    return false;
  struct stat st {};
  if (save_rules::valid_stamp(*stamp) && save_rules::valid_user(*user) &&
      stat((*path = backup_zip_path(*stamp, *user, *title)).c_str(), &st) == 0 &&
      S_ISREG(st.st_mode))
    return true;
  fail(res, 404, "not_found", "There is no such backup.");
  return false;
}

void list_saves(Request &req, Response &res) {
  Response quiet;
  const bool include_names = identity_allowed(req, quiet);
  int32_t login_users[4] = {-1, -1, -1, -1};
  if (sceUserServiceGetLoginUserIdList(login_users) != 0)
    login_users[0] = login_users[1] = login_users[2] = login_users[3] = -1;
  const std::string running = running_title();
  cJSON *data = cJSON_CreateObject();
  cJSON *user_nodes = cJSON_AddArrayToObject(data, "users");
  cJSON *items = cJSON_AddArrayToObject(data, "items");
  for (const std::string &user : list_users()) {
    const int user_id = static_cast<int>(std::strtoul(user.c_str(), nullptr, 16));
    cJSON *user_node = cJSON_CreateObject();
    cJSON_AddStringToObject(user_node, "id", user.c_str());
    char display_name[64] = {};
    if (include_names &&
        sceUserServiceGetUserName(user_id, display_name, sizeof(display_name)) == 0 &&
        display_name[0])
      cJSON_AddStringToObject(user_node, "name", display_name);
    else
      cJSON_AddNullToObject(user_node, "name");
    cJSON_AddBoolToObject(user_node, "signed_in",
                          std::find(login_users, login_users + 4, user_id) != login_users + 4);
    cJSON_AddItemToArray(user_nodes, user_node);
    for (const bool ps4 : {false, true}) {
      const std::string base =
          std::string(kHome) + "/" + user + (ps4 ? "/savedata" : "/savedata_prospero");
      for (const std::string &title : list_directory_names(base, remote_apps::valid_title_id)) {
        bool found_ps4 = false;
        if (save_directory(user, title, &found_ps4) != base + "/" + title)
          continue;
        const std::vector<SaveFile> files = list_save_files(base + "/" + title, ps4);
        if (files.empty())
          continue;
        cJSON *item = cJSON_CreateObject();
        cJSON *slots = cJSON_CreateArray();
        uint64_t size = 0;
        time_t modified = 0;
        Json any_param = json(nullptr);
        for (const SaveFile &file : files) {
          size += file.size;
          modified = std::max(modified, file.mtime);
          std::string slot;
          if (save_rules::file_kind(file.name, ps4, &slot) != save_rules::Kind::Image ||
              save_rules::backup_copy(slot))
            continue;
          cJSON *slot_node = cJSON_CreateObject();
          cJSON_AddStringToObject(slot_node, "name", slot.c_str());
          Json param = ps4 ? json(nullptr) : read_slot_param(user, title, slot);
          cJSON_AddStringToObject(slot_node, "subtitle",
                                  onion_cjson::string_item(param.get(), "SUBTITLE", ""));
          cJSON_AddStringToObject(slot_node, "detail",
                                  onion_cjson::string_item(param.get(), "DETAIL", ""));
          cJSON_AddNumberToObject(slot_node, "size", static_cast<double>(file.size));
          cJSON_AddNumberToObject(slot_node, "modified", static_cast<double>(file.mtime));
          cJSON_AddItemToArray(slots, slot_node);
          if (!any_param && param)
            any_param = std::move(param);
        }
        cJSON_AddStringToObject(item, "user", user.c_str());
        cJSON_AddStringToObject(item, "title_id", title.c_str());
        cJSON_AddStringToObject(item, "name", title_name(title, any_param.get()).c_str());
        cJSON_AddStringToObject(item, "platform", ps4 ? "ps4" : "ps5");
        cJSON_AddStringToObject(item, "icon", ("/api/v1/apps/" + title + "/icon").c_str());
        cJSON_AddNumberToObject(item, "size", static_cast<double>(size));
        cJSON_AddNumberToObject(item, "modified", static_cast<double>(modified));
        cJSON_AddNumberToObject(item, "files", static_cast<double>(files.size()));
        cJSON_AddBoolToObject(item, "running", title == running);
        cJSON_AddItemToObject(item, "slots", slots);
        cJSON_AddItemToArray(items, item);
      }
    }
  }
  if (running.empty())
    cJSON_AddNullToObject(data, "running");
  else
    cJSON_AddStringToObject(data, "running", running.c_str());
  cJSON_AddNumberToObject(data, "free_bytes", static_cast<double>(available_bytes("/data")));
  cJSON_AddStringToObject(data, "folder", kRoot);
  ok(res, data);
}

void list_backups(Request &, Response &res) {
  cJSON *data = cJSON_CreateObject();
  cJSON *items = cJSON_AddArrayToObject(data, "items");
  std::vector<std::string> stamps = list_directory_names(kRoot, save_rules::valid_stamp);
  std::reverse(stamps.begin(), stamps.end());
  for (const std::string &stamp : stamps) {
    const std::string stamp_dir = std::string(kRoot) + "/" + stamp;
    for (const std::string &user : list_directory_names(stamp_dir, save_rules::valid_user)) {
      DIR *handle = opendir((stamp_dir + "/" + user).c_str());
      if (!handle)
        continue;
      while (const dirent *entry = readdir(handle)) {
        const std::string file_name = entry->d_name;
        if (file_name.size() != 13 || file_name.compare(9, 4, ".zip") != 0 ||
            !remote_apps::valid_title_id(file_name.substr(0, 9)))
          continue;
        const std::string title = file_name.substr(0, 9);
        struct stat st {};
        if (stat(backup_zip_path(stamp, user, title).c_str(), &st) != 0 || !S_ISREG(st.st_mode))
          continue;
        const std::string kind = stamp.size() == 17 ? std::string("backup") : stamp.substr(18);
        cJSON *item = cJSON_CreateObject();
        cJSON_AddStringToObject(item, "id", (stamp + "/" + user + "/" + title).c_str());
        cJSON_AddStringToObject(item, "stamp", stamp.c_str());
        cJSON_AddStringToObject(item, "kind", kind.c_str());
        cJSON_AddStringToObject(item, "user", user.c_str());
        cJSON_AddStringToObject(item, "title_id", title.c_str());
        cJSON_AddStringToObject(item, "name", title_name(title, nullptr).c_str());
        cJSON_AddNumberToObject(item, "size", static_cast<double>(st.st_size));
        cJSON_AddNumberToObject(item, "created", static_cast<double>(st.st_mtime));
        cJSON_AddItemToArray(items, item);
      }
      closedir(handle);
    }
  }
  cJSON_AddNumberToObject(data, "free_bytes", static_cast<double>(available_bytes("/data")));
  cJSON_AddStringToObject(data, "folder", kRoot);
  ok(res, data);
}

void get_save_job(Request &, Response &res) {
  std::lock_guard<std::mutex> lock(save_job.mutex);
  ok(res, save_job_json());
}

void start_backup_job(Request &req, Response &res) {
  Json body = json_body(req, res);
  if (!body)
    return;
  const char *user = onion_cjson::string_item(body.get(), "user", "");
  const char *title = onion_cjson::string_item(body.get(), "title_id", "");
  if ((user[0] && !save_rules::valid_user(user)) ||
      (title[0] && (!user[0] || !remote_apps::valid_title_id(title)))) {
    fail(res, 400, "bad_request", "Give a user, or a user and a title_id, or nothing for all.");
    return;
  }
  auto tasks = std::make_unique<std::vector<BackupTask>>();
  uint64_t total = 0;
  for (const std::string &candidate_user : list_users()) {
    if (user[0] && candidate_user != user)
      continue;
    for (const bool ps4 : {false, true}) {
      const std::string base = std::string(kHome) + "/" + candidate_user +
                               (ps4 ? "/savedata" : "/savedata_prospero");
      for (const std::string &candidate_title :
           list_directory_names(base, remote_apps::valid_title_id)) {
        bool found_ps4 = false;
        if ((title[0] && candidate_title != title) ||
            save_directory(candidate_user, candidate_title, &found_ps4) !=
                base + "/" + candidate_title)
          continue;
        uint64_t size = 0;
        for (const SaveFile &file : list_save_files(base + "/" + candidate_title, ps4))
          size += file.size;
        if (!size)
          continue;
        total += size;
        tasks->push_back({candidate_user, candidate_title, size});
      }
    }
  }
  if (tasks->empty()) {
    fail(res, 404, "not_found",
         title[0] ? "This user has no save of that game." : "There are no saves to back up.");
    return;
  }
  if (title[0] && running_title() == title) {
    fail(res, 409, "game_running", "Close the game first: it may be writing its save right now.");
    return;
  }
  if (available_bytes("/data") < total + save_rules::kFreeMargin) {
    fail(res, 507, "no_space", "Not enough free space on the console for this backup.");
    return;
  }
  const std::string stamp = save_rules::make_stamp(time(nullptr));
  if (!begin_save_job(res, "backup", total, tasks->size(), stamp))
    return;
  if (!spawn_worker(res, backup_worker, tasks.get()))
    return;
  tasks.release();
  std::lock_guard<std::mutex> lock(save_job.mutex);
  ok(res, save_job_json(), 202);
}

void restore_backup(Request &req, Response &res) {
  std::string stamp;
  std::string user;
  std::string title;
  std::string path;
  if (!backup_param(req, res, &stamp, &user, &title, &path))
    return;
  Json body = json_body(req, res);
  if (!body)
    return;
  const bool force = cJSON_IsTrue(onion_cjson::item(body.get(), "force"));
  bool ps4 = false;
  const std::string target_dir = save_directory(user, title, &ps4);
  if (target_dir.empty()) {
    fail(res, 409, "no_save",
         "This user has no save of the game yet. Start the game once as this user and save, "
         "then restore.");
    return;
  }
  if (running_title() == title) {
    fail(res, 409, "game_running", "Close the game first: it may be writing its save right now.");
    return;
  }
  save_rules::Plan plan;
  std::string manifest;
  std::string error;
  if (!saves::check_zip(path, title, ps4, &plan, &manifest, &error)) {
    fail(res, 422, "bad_zip", error.c_str());
    return;
  }
  Json parsed_manifest = json(onion_cjson::parse_exact(manifest.data(), manifest.size()));
  const std::string refusal =
      save_rules::restore_refusal(onion_cjson::string_item(parsed_manifest.get(), "user", ""),
                                  onion_cjson::string_item(parsed_manifest.get(), "console", ""),
                                  user, console_tag(), force);
  if (refusal == "other_console") {
    fail(res, 409, "other_console",
         "This backup was made on another PS5. Save images open only on the console that made "
         "them.");
    return;
  }
  if (refusal == "other_user") {
    fail(res, 409, "other_user",
         "This backup belongs to another user. Save images open only for the account that made "
         "them.");
    return;
  }
  if (refusal == "unverified") {
    fail(res, 409, "unverified",
         "This zip does not say which console and user made it. Send force to restore it anyway "
         "(the current save is backed up first).");
    return;
  }
  uint64_t current_size = 0;
  for (const SaveFile &file : list_save_files(target_dir, ps4))
    current_size += file.size;
  if (available_bytes(kHome) < current_size + plan.total + save_rules::kFreeMargin) {
    fail(res, 507, "no_space", "Not enough free space on the console to restore this backup.");
    return;
  }
  if (!begin_save_job(res, "restore", current_size + plan.total, 1, stamp))
    return;
  {
    std::lock_guard<std::mutex> lock(save_job.mutex);
    save_job.restore_zip = path;
    save_job.user = user;
    save_job.title = title;
    save_job.restore_ps4 = ps4;
  }
  if (!spawn_worker(res, restore_worker, nullptr))
    return;
  std::lock_guard<std::mutex> lock(save_job.mutex);
  ok(res, save_job_json(), 202);
}

void download_backup(Request &req, Response &res) {
  std::string stamp;
  std::string user;
  std::string title;
  std::string path;
  if (!backup_param(req, res, &stamp, &user, &title, &path))
    return;
  const int fd = open(path.c_str(), O_RDONLY);
  struct stat st {};
  if (fd < 0 || fstat(fd, &st) != 0 || !S_ISREG(st.st_mode)) {
    if (fd >= 0)
      close(fd);
    fail(res, 404, "not_found", "There is no such backup.");
    return;
  }
  res.content_type = "application/zip";
  res.headers.emplace_back("Content-Disposition",
                           "attachment; filename=\"" + title + "_" + stamp + ".zip\"");
  res.headers.emplace_back("Cache-Control", "no-store");
  res.file_fd = fd;
  res.file_length = st.st_size;
}

void delete_backup(Request &req, Response &res) {
  std::string stamp;
  std::string user;
  std::string title;
  std::string path;
  if (!backup_param(req, res, &stamp, &user, &title, &path))
    return;
  {
    std::lock_guard<std::mutex> lock(save_job.mutex);
    if (save_job.running && save_job.restore_zip == path) {
      fail(res, 409, "busy", "This backup is being restored right now.");
      return;
    }
  }
  remove_backup(path);
  changed("saves");
  ok(res, nullptr);
}

bool zip_head(const uint8_t *bytes, size_t size) {
  return size >= 4 && std::memcmp(bytes, "PK\x03\x04", 4) == 0;
}

void upload_backup(Request &req, Response &res) {
  std::string user;
  std::string title;
  if (!user_param(req, res, &user) || !title_param(req, res, &title))
    return;
  bool ps4 = false;
  if (save_directory(user, title, &ps4).empty()) {
    fail(res, 409, "no_save",
         "This user has no save of the game yet. Start the game once as this user and save, "
         "then upload.");
    return;
  }
  if (static_cast<uint64_t>(req.content_length) > kMaxUploadBytes) {
    fail(res, 413, "payload_too_large", "A save zip is at most 8 GiB.");
    return;
  }
  const std::string stamp = save_rules::make_stamp(time(nullptr), "-upload");
  const std::string folder = std::string(kRoot) + "/" + stamp + "/" + user;
  if (!make_folders(folder)) {
    fail(res, 500, "io", "The backup folder could not be made.");
    return;
  }
  bool replaced = false;
  if (!receive_large_file(req, res, folder, title + ".zip", zip_head, &replaced,
                          "This is not a zip file.")) {
    (void)rmdir(folder.c_str());
    (void)rmdir(folder.substr(0, folder.rfind('/')).c_str());
    return;
  }
  const std::string path = folder + "/" + title + ".zip";
  save_rules::Plan plan;
  std::string manifest;
  std::string error;
  if (!saves::check_zip(path, title, ps4, &plan, &manifest, &error)) {
    remove_backup(path);
    fail(res, 422, "bad_zip", error.c_str());
    return;
  }
  Json parsed_manifest = json(onion_cjson::parse_exact(manifest.data(), manifest.size()));
  const char *manifest_title =
      onion_cjson::string_item(parsed_manifest.get(), "title_id", title.c_str());
  if (title != manifest_title) {
    remove_backup(path);
    const std::string mismatch =
        std::string("This zip is a save of ") + manifest_title + ", not " + title + ".";
    fail(res, 422, "bad_zip", mismatch.c_str());
    return;
  }
  const std::string refusal =
      save_rules::restore_refusal(onion_cjson::string_item(parsed_manifest.get(), "user", ""),
                                  onion_cjson::string_item(parsed_manifest.get(), "console", ""),
                                  user, console_tag(), false);
  cJSON *data = cJSON_CreateObject();
  cJSON_AddStringToObject(data, "id", (stamp + "/" + user + "/" + title).c_str());
  cJSON_AddStringToObject(data, "title_id", title.c_str());
  cJSON_AddStringToObject(data, "user", user.c_str());
  cJSON_AddNumberToObject(data, "files", static_cast<double>(plan.files.size()));
  cJSON_AddNumberToObject(data, "bytes", static_cast<double>(plan.total));
  cJSON_AddStringToObject(data, "check", refusal.c_str());
  changed("saves");
  ok(res, data, 201);
}

}

void register_saves() {
  constexpr unsigned kDanger = Authed | Mutating | Dangerous;
  route(Method::Get, "/api/v1/saves", Authed, list_saves);
  route(Method::Get, "/api/v1/saves/backups", Authed, list_backups);
  route(Method::Get, "/api/v1/saves/job", Authed, get_save_job);
  route(Method::Post, "/api/v1/saves/backup", Authed | Mutating, start_backup_job);
  route(Method::Get, "/api/v1/saves/backups/{stamp}/{user}/{title}/zip", Authed, download_backup);
  route(Method::Delete, "/api/v1/saves/backups/{stamp}/{user}/{title}", kDanger, delete_backup);
  route(Method::Post, "/api/v1/saves/backups/{stamp}/{user}/{title}/restore", kDanger,
        restore_backup);
  route(Method::Post, "/api/v1/saves/{user}/{title}/upload", kDanger | Streamed | Large,
        upload_backup);
}

}
