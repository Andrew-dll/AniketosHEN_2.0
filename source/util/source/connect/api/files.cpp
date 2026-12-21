#include "api_common.hpp"
#include "connect/api.hpp"
#include "connect/files_rules.hpp"
#include "connect/files_tree.hpp"
#include "connect/files_zip.hpp"
#include "connect/look_rules.hpp"
#include "connect/package_rules.hpp"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <dirent.h>
#include <mutex>
#include <pthread.h>
#include <set>
#include <string>
#include <strings.h>
#include <sys/mount.h>
#include <sys/param.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>
#include <utility>
#include <vector>

namespace web::api {
namespace {

namespace rules = web::files_rules;
namespace tree = web::files_tree;
using rules::Err;
using Roots = std::vector<rules::Root>;

constexpr size_t kMaxListEntries = 5000;
constexpr size_t kMaxSearchResults = 2000;
constexpr size_t kMaxVisitedEntries = 200000;
constexpr int kSearchBudgetSec = 8;
constexpr size_t kMaxTextBytes = 1024 * 1024;
constexpr size_t kDefaultTextBytes = 64 * 1024;
constexpr size_t kMaxJobPaths = 1000;
constexpr size_t kMaxJobFailures = 50;
constexpr uint64_t kMaxMeasuredEntries = 1000000;
constexpr size_t kUploadChunk = 1024 * 1024;
constexpr uint64_t kEntryBudgetSlack = 1000;

bool answer(Response &res, Err e) {
  if (e == Err::None)
    return true;
  fail(res, rules::status(e), rules::code(e), rules::message(e));
  return false;
}

std::string query(const Request &req, const char *name) {
  const auto it = req.query.find(name);
  return it == req.query.end() ? std::string() : it->second;
}

std::string base_name(const std::string &path) {
  return path.substr(path.find_last_of('/') + 1);
}

Roots roots() {
  Roots out;
  char real[PATH_MAX];
  if (realpath("/data", real))
    out.push_back({"data", "/data", real, "Internal storage", "internal", true});
  std::vector<std::string> drives;
  if (DIR *dir = opendir("/mnt")) {
    while (const dirent *entry = readdir(dir)) {
      const std::string path = std::string("/mnt/") + entry->d_name;
      struct statfs st {};
      if (rules::drive_mount(path) && statfs(path.c_str(), &st) == 0 &&
          path == st.f_mntonname)
        drives.push_back(path);
    }
    closedir(dir);
  }
  std::sort(drives.begin(), drives.end());
  for (const std::string &path : drives) {
    const std::string id = path.substr(5);
    const bool usb = id.compare(0, 3, "usb") == 0;
    out.push_back({id, path, realpath(path.c_str(), real) ? real : path,
                   (usb ? "USB drive " : "Extended storage ") + id.substr(3),
                   usb ? "usb" : "ext", usb});
  }
  out.push_back({"system", "/", "/", "System", "system", false});
  return out;
}

bool may_read(const Request &req, Response &res, const std::string &real, const Roots &all) {
  if (!answer(res, rules::may_read(real)))
    return false;
  struct statfs fs {};
  if (statfs(real.c_str(), &fs) == 0 && rules::special_fs(fs.f_fstypename))
    return answer(res, Err::Forbidden);
  return rules::may_write_in(real, all) == Err::None ||
         rules::may_change(real, all) == Err::None || require_trusted(req, res);
}

bool read_param(const Request &req, Response &res, const char *name, const Roots &all,
                std::string *real) {
  return answer(res, rules::resolve(query(req, name), real)) && may_read(req, res, *real, all);
}

const char *type_of(mode_t mode) {
  return S_ISDIR(mode) ? "dir" : S_ISREG(mode) ? "file" : S_ISLNK(mode) ? "link" : "other";
}

bool is_part(const std::string &name) {
  const size_t length = std::strlen(rules::kPart);
  return name.size() > length && name.compare(name.size() - length, length, rules::kPart) == 0;
}

bool path_exists(const std::string &path, Response &res, bool *exists) {
  struct stat st {};
  if (lstat(path.c_str(), &st) == 0) {
    *exists = true;
    return true;
  }
  const int error = errno;
  if (error == ENOENT) {
    *exists = false;
    return true;
  }
  return answer(res, rules::from_errno(error));
}

bool write_all(int fd, const uint8_t *data, size_t size) {
  for (size_t done = 0; done < size;) {
    const ssize_t written = write(fd, data + done, size - done);
    if (written < 0) {
      if (errno == EINTR)
        continue;
      return false;
    }
    if (written == 0) {
      errno = EIO;
      return false;
    }
    done += static_cast<size_t>(written);
  }
  return true;
}

bool read_exact(Request &req, void *data, size_t size, Response &res) {
  auto *out = static_cast<uint8_t *>(data);
  for (size_t filled = 0; filled < size;) {
    size_t got = 0;
    if (!read_body(req, out + filled, size - filled, &got) || got == 0) {
      fail(res, 400, "incomplete", "The upload ended early.");
      return false;
    }
    filled += got;
  }
  return true;
}

uint64_t margin_for(const std::string &real, const Roots &all) {
  const rules::Root *root = rules::writable_root(real, all);
  return root && root->kind == "internal" ? web::package_rules::kFreeSpaceMargin : 0;
}

bool check_writable_dir(const std::string &dir, const Roots &all, Response &res,
                        struct stat *dir_st) {
  const rules::Root *root = rules::writable_root(dir, all);
  struct stat root_st {};
  if (!root || stat(root->real.c_str(), &root_st) != 0)
    return answer(res, Err::ReadOnly);
  return answer(res, tree::check_dir(dir, root_st.st_dev, dir_st));
}

bool validate_target(const std::string &dir, uint64_t size, const Roots &all, Response &res,
                     struct stat *dir_st) {
  return check_writable_dir(dir, all, res, dir_st) &&
         answer(res, tree::room(dir, size, margin_for(dir, all)));
}

bool rename_on_conflict(const cJSON *body) {
  return std::strcmp(onion_cjson::string_item(body, "on_conflict", ""), "rename") == 0;
}

const cJSON *paths_array(const cJSON *body, Response &res) {
  const cJSON *paths = onion_cjson::item(body, "paths");
  const int count = cJSON_IsArray(paths) ? cJSON_GetArraySize(paths) : 0;
  if (count < 1 || static_cast<size_t>(count) > kMaxJobPaths) {
    fail(res, 400, "bad_path", "Send \"paths\": 1 to 1000 paths.");
    return nullptr;
  }
  return paths;
}

void get_roots(Request &, Response &res) {
  cJSON *data = cJSON_CreateArray();
  for (const rules::Root &root : roots()) {
    cJSON *item = cJSON_CreateObject();
    cJSON_AddStringToObject(item, "id", root.id.c_str());
    cJSON_AddStringToObject(item, "path", root.path.c_str());
    cJSON_AddStringToObject(item, "label", root.label.c_str());
    cJSON_AddStringToObject(item, "kind", root.kind.c_str());
    cJSON_AddBoolToObject(item, "writable", root.writable);
    struct statvfs st {};
    const bool known = statvfs(root.real.c_str(), &st) == 0;
    const double unit = known ? static_cast<double>(st.f_frsize) : 0;
    cJSON_AddNumberToObject(item, "total",
                            known ? static_cast<double>(st.f_blocks) * unit : 0);
    cJSON_AddNumberToObject(item, "free",
                            known ? static_cast<double>(st.f_bavail) * unit : 0);
    cJSON_AddItemToArray(data, item);
  }
  ok(res, data);
}

struct Entry {
  std::string name;
  struct stat st {};
};

void list_directory(Request &req, Response &res) {
  const Roots all = roots();
  std::string real;
  if (!read_param(req, res, "path", all, &real))
    return;
  const bool hidden = query(req, "hidden") == "1";
  DIR *dir = opendir(real.c_str());
  if (!dir) {
    answer(res, errno == ENOTDIR ? Err::BadPath : rules::from_errno(errno));
    return;
  }
  std::vector<Entry> entries;
  bool truncated = false;
  while (const dirent *entry = readdir(dir)) {
    const std::string name = entry->d_name;
    if (name == "." || name == ".." || (!hidden && (name[0] == '.' || is_part(name))))
      continue;
    if (entries.size() >= kMaxListEntries) {
      truncated = true;
      break;
    }
    Entry item{name};
    if (lstat(rules::join(real, name).c_str(), &item.st) == 0)
      entries.push_back(std::move(item));
  }
  closedir(dir);
  std::sort(entries.begin(), entries.end(), [](const Entry &a, const Entry &b) {
    const bool a_dir = S_ISDIR(a.st.st_mode);
    const bool b_dir = S_ISDIR(b.st.st_mode);
    if (a_dir != b_dir)
      return a_dir;
    const int order = strcasecmp(a.name.c_str(), b.name.c_str());
    return order != 0 ? order < 0 : a.name < b.name;
  });
  cJSON *items = cJSON_CreateArray();
  for (const Entry &entry : entries) {
    cJSON *item = cJSON_CreateObject();
    cJSON_AddStringToObject(item, "name", entry.name.c_str());
    cJSON_AddStringToObject(item, "type", type_of(entry.st.st_mode));
    cJSON_AddNumberToObject(
        item, "size",
        S_ISREG(entry.st.st_mode) ? static_cast<double>(entry.st.st_size) : 0);
    cJSON_AddNumberToObject(item, "mtime", static_cast<double>(entry.st.st_mtime));
    cJSON_AddNumberToObject(item, "mode", static_cast<double>(entry.st.st_mode & 07777));
    cJSON_AddItemToArray(items, item);
  }
  cJSON *data = cJSON_CreateObject();
  cJSON_AddStringToObject(data, "path", rules::shown(real, all).c_str());
  cJSON_AddStringToObject(data, "root", rules::root_id(real, all).c_str());
  cJSON_AddBoolToObject(data, "writable", rules::may_write_in(real, all) == Err::None);
  cJSON_AddItemToObject(data, "entries", items);
  cJSON_AddBoolToObject(data, "truncated", truncated);
  ok(res, data);
}

void stat_path(Request &req, Response &res) {
  const Roots all = roots();
  std::string real;
  if (!read_param(req, res, "path", all, &real))
    return;
  struct stat st {};
  if (lstat(real.c_str(), &st) != 0) {
    answer(res, rules::from_errno(errno));
    return;
  }
  const bool is_dir = S_ISDIR(st.st_mode);
  cJSON *data = cJSON_CreateObject();
  cJSON_AddStringToObject(data, "path", rules::shown(real, all).c_str());
  cJSON_AddStringToObject(data, "type", type_of(st.st_mode));
  cJSON_AddNumberToObject(data, "size", is_dir ? 0 : static_cast<double>(st.st_size));
  cJSON_AddNumberToObject(data, "mtime", static_cast<double>(st.st_mtime));
  cJSON_AddNumberToObject(data, "mode", static_cast<double>(st.st_mode & 07777));
  cJSON_AddBoolToObject(
      data, "writable",
      (is_dir ? rules::may_write_in(real, all) : rules::may_change(real, all)) == Err::None);
  if (is_dir) {
    if (DIR *dir = opendir(real.c_str())) {
      size_t items = 0;
      const bool hidden = query(req, "hidden") == "1";
      while (const dirent *entry = readdir(dir)) {
        if (std::strcmp(entry->d_name, ".") && std::strcmp(entry->d_name, "..") &&
            (hidden || (entry->d_name[0] != '.' && !is_part(entry->d_name))) &&
            ++items >= kMaxVisitedEntries)
          break;
      }
      closedir(dir);
      cJSON_AddNumberToObject(data, "items", static_cast<double>(items));
    }
  }
  ok(res, data);
}

const char *preview_type(const std::string &name) {
  static const struct {
    const char *ext;
    const char *type;
  } kTypes[] = {
      {"png", "image/png"},   {"jpg", "image/jpeg"},  {"jpeg", "image/jpeg"},
      {"gif", "image/gif"},   {"webp", "image/webp"}, {"bmp", "image/bmp"},
      {"mp4", "video/mp4"},   {"m4v", "video/mp4"},   {"webm", "video/webm"},
      {"mov", "video/quicktime"}, {"mkv", "video/x-matroska"},
      {"mp3", "audio/mpeg"},  {"wav", "audio/wav"},   {"ogg", "audio/ogg"},
      {"m4a", "audio/mp4"},   {"flac", "audio/flac"}, {"aac", "audio/aac"},
      {"pdf", "application/pdf"},
  };
  static const char *kText[] = {"txt", "log", "ini", "cfg", "conf", "json", "xml", "md",
                                "csv", "yml", "yaml", "lua", "js",  "css",  "html", "htm",
                                "sh",  "py",  "c",   "h",   "cpp", "hpp", "toml"};
  const size_t dot = name.find_last_of('.');
  if (dot == std::string::npos || dot == 0)
    return "application/octet-stream";
  const std::vector<std::string> ext = rules::parse_ext(name.substr(dot + 1));
  if (ext.empty())
    return "application/octet-stream";
  for (const auto &type : kTypes) {
    if (ext[0] == type.ext)
      return type.type;
  }
  for (const char *text : kText) {
    if (ext[0] == text)
      return "text/plain; charset=utf-8";
  }
  return "application/octet-stream";
}

std::string disposition(const std::string &name, bool inline_view) {
  std::string ascii;
  std::string encoded;
  static const char kHex[] = "0123456789ABCDEF";
  for (const char ch : name) {
    const unsigned char c = static_cast<unsigned char>(ch);
    ascii += c >= 0x20 && c < 0x7f && c != '"' && c != '\\' && c != ';' ? ch : '_';
    if (std::isalnum(c) || c == '.' || c == '-' || c == '_') {
      encoded += ch;
    } else {
      encoded += '%';
      encoded += kHex[c >> 4];
      encoded += kHex[c & 15];
    }
  }
  return std::string(inline_view ? "inline" : "attachment") + "; filename=\"" + ascii +
         "\"; filename*=UTF-8''" + encoded;
}

void download(Request &req, Response &res) {
  const Roots all = roots();
  std::string real;
  if (!read_param(req, res, "path", all, &real))
    return;
  int fd = -1;
  struct stat st {};
  if (!answer(res, tree::open_file(real, &fd, &st)))
    return;
  const long long size = static_cast<long long>(st.st_size);
  long long first = 0;
  long long last = size - 1;
  const auto range = req.headers.find("range");
  switch (web::look_rules::parse_range(range == req.headers.end() ? "" : range->second, size,
                                       &first, &last)) {
  case web::look_rules::Range::Unsatisfiable:
    close(fd);
    fail(res, 416, "range_not_satisfiable", "Ask for one byte range inside the file.");
    res.headers.emplace_back("Content-Range", "bytes */" + std::to_string(size));
    return;
  case web::look_rules::Range::Part:
    res.status = 206;
    res.headers.emplace_back("Content-Range", "bytes " + std::to_string(first) + "-" +
                                                  std::to_string(last) + "/" +
                                                  std::to_string(size));
    break;
  case web::look_rules::Range::Whole:
    break;
  }
  const bool inline_view = query(req, "inline") == "1";
  const std::string name = base_name(real);
  res.content_type = inline_view ? preview_type(name) : "application/octet-stream";
  res.headers.emplace_back("Content-Disposition", disposition(name, inline_view));
  res.headers.emplace_back("Accept-Ranges", "bytes");
  res.file_fd = fd;
  res.file_offset = first;
  res.file_length = size == 0 ? 0 : last - first + 1;
}

void text(Request &req, Response &res) {
  const Roots all = roots();
  std::string real;
  if (!read_param(req, res, "path", all, &real))
    return;
  size_t max = kDefaultTextBytes;
  if (const std::string value = query(req, "max"); !value.empty()) {
    char *end = nullptr;
    const unsigned long long n = std::strtoull(value.c_str(), &end, 10);
    if (*end || n < 1 || n > kMaxTextBytes) {
      fail(res, 400, "bad_max", "max is 1 to 1048576 bytes.");
      return;
    }
    max = static_cast<size_t>(n);
  }
  int fd = -1;
  struct stat st {};
  if (!answer(res, tree::open_file(real, &fd, &st)))
    return;
  std::string bytes(max, '\0');
  size_t got = 0;
  int read_error = 0;
  while (got < max) {
    const ssize_t n = read(fd, bytes.data() + got, max - got);
    if (n < 0) {
      if (errno == EINTR)
        continue;
      read_error = errno;
      break;
    }
    if (n == 0)
      break;
    got += static_cast<size_t>(n);
  }
  close(fd);
  if (read_error) {
    answer(res, rules::from_errno(read_error));
    return;
  }
  bytes.resize(got);
  const bool truncated = static_cast<uint64_t>(st.st_size) > got;
  const bool utf8 = rules::utf8_text(bytes, truncated);
  cJSON *data = cJSON_CreateObject();
  cJSON_AddStringToObject(data, "text", utf8 ? bytes.c_str() : "");
  cJSON_AddBoolToObject(data, "truncated", truncated);
  cJSON_AddStringToObject(data, "encoding", utf8 ? "utf-8" : "binary");
  cJSON_AddNumberToObject(data, "size", static_cast<double>(st.st_size));
  cJSON_AddNumberToObject(data, "mtime", static_cast<double>(st.st_mtime));
  ok(res, data);
}

void search(Request &req, Response &res) {
  const Roots all = roots();
  std::string real;
  if (!read_param(req, res, "path", all, &real))
    return;
  rules::Filter filter;
  filter.q = query(req, "q");
  for (char &c : filter.q) {
    if (c >= 'A' && c <= 'Z')
      c = static_cast<char>(c - 'A' + 'a');
  }
  const std::string type = query(req, "type");
  filter.type = type == "file" ? 1 : type == "dir" ? 2 : 0;
  filter.ext = rules::parse_ext(query(req, "ext"));
  const std::pair<const char *, int64_t *> bounds[] = {{"min_size", &filter.min_size},
                                                       {"max_size", &filter.max_size}};
  for (const auto &[key, bound] : bounds) {
    if (const std::string value = query(req, key); !value.empty()) {
      char *end = nullptr;
      const long long n = std::strtoll(value.c_str(), &end, 10);
      if (*end || n < 0) {
        fail(res, 400, "bad_size", "Sizes are whole numbers of bytes.");
        return;
      }
      *bound = n;
    }
  }
  struct stat start {};
  const bool any_fs = trusted(req);
  const bool hidden = query(req, "hidden") == "1";
  if (stat(real.c_str(), &start) != 0) {
    answer(res, rules::from_errno(errno));
    return;
  }
  const auto deadline =
      std::chrono::steady_clock::now() + std::chrono::seconds(kSearchBudgetSec);
  std::vector<std::string> stack{real};
  cJSON *results = cJSON_CreateArray();
  size_t found = 0;
  size_t visited = 0;
  bool truncated = false;
  while (!stack.empty() && !truncated) {
    const std::string dir = std::move(stack.back());
    stack.pop_back();
    DIR *current = opendir(dir.c_str());
    if (!current)
      continue;
    while (const dirent *entry = readdir(current)) {
      if (!std::strcmp(entry->d_name, ".") || !std::strcmp(entry->d_name, "..") ||
          (!hidden && (entry->d_name[0] == '.' || is_part(entry->d_name))))
        continue;
      if (++visited > kMaxVisitedEntries || found >= kMaxSearchResults ||
          ((visited & 255) == 0 && std::chrono::steady_clock::now() > deadline)) {
        truncated = true;
        break;
      }
      const std::string path = rules::join(dir, entry->d_name);
      struct stat st {};
      if (rules::may_read(path) != Err::None || lstat(path.c_str(), &st) != 0)
        continue;
      const bool is_dir = S_ISDIR(st.st_mode);
      if (is_dir && (any_fs || st.st_dev == start.st_dev))
        stack.push_back(path);
      if (!rules::matches(filter, entry->d_name, is_dir, S_ISREG(st.st_mode) ? st.st_size : 0))
        continue;
      cJSON *item = cJSON_CreateObject();
      cJSON_AddStringToObject(item, "path", rules::shown(path, all).c_str());
      cJSON_AddStringToObject(item, "name", entry->d_name);
      cJSON_AddStringToObject(item, "type", type_of(st.st_mode));
      cJSON_AddNumberToObject(item, "size",
                              S_ISREG(st.st_mode) ? static_cast<double>(st.st_size) : 0);
      cJSON_AddNumberToObject(item, "mtime", static_cast<double>(st.st_mtime));
      cJSON_AddItemToArray(results, item);
      ++found;
    }
    closedir(current);
  }
  cJSON *data = cJSON_CreateObject();
  cJSON_AddItemToObject(data, "results", results);
  cJSON_AddNumberToObject(data, "visited", static_cast<double>(visited));
  cJSON_AddBoolToObject(data, "truncated", truncated);
  ok(res, data);
}

struct Part {
  std::string path;
  struct stat st {};
  int fd = -1;
  bool committed = false;
  ~Part() {
    if (fd >= 0)
      close(fd);
    if (!path.empty() && !committed)
      rules::drop(path, st);
  }
};

std::atomic<bool> uploading{false};

void upload(Request &req, Response &res) {
  const Roots all = roots();
  std::string dir;
  if (!answer(res, rules::resolve(query(req, "dir"), &dir)) ||
      !answer(res, rules::may_write_in(dir, all)))
    return;
  const std::string name = query(req, "name");
  const bool rename = query(req, "on_conflict") == "rename";
  if (!rules::new_name(name)) {
    answer(res, Err::BadName);
    return;
  }
  {
    std::string available;
    if (!answer(res, rules::free_name(dir, name, rename, &available)))
      return;
  }
  if (uploading.exchange(true)) {
    fail(res, 409, "busy", "Another upload is running.");
    return;
  }
  struct UploadSlot {
    ~UploadSlot() { uploading = false; }
  } slot;
  const uint64_t size = static_cast<uint64_t>(req.content_length);
  struct stat dir_st {};
  if (!validate_target(dir, size, all, res, &dir_st))
    return;
  Part part;
  if (!answer(res, tree::open_part(dir, name, &part.path, &part.fd, &part.st, &dir_st)))
    return;
  std::vector<uint8_t> buffer(kUploadChunk);
  for (uint64_t received = 0; received < size;) {
    const size_t want = static_cast<size_t>(std::min<uint64_t>(kUploadChunk, size - received));
    if (!read_exact(req, buffer.data(), want, res))
      return;
    if (!write_all(part.fd, buffer.data(), want)) {
      const int error = errno;
      answer(res, rules::from_errno(error));
      return;
    }
    received += want;
  }
  struct stat part_st {};
  const bool same = fstat(part.fd, &part_st) == 0 && part_st.st_dev == dir_st.st_dev &&
                    part_st.st_ino == part.st.st_ino && rules::same_folder(dir, &dir_st);
  const int sync_error = fsync(part.fd) == 0 ? 0 : errno;
  close(part.fd);
  part.fd = -1;
  if (sync_error || !same) {
    answer(res, sync_error ? rules::from_errno(sync_error) : Err::ReadOnly);
    return;
  }
  std::string made;
  if (!answer(res, rules::may_write_in(dir, roots())) ||
      !answer(res, rules::commit_file(part.path, dir, name, rename, &made, &dir_st)))
    return;
  part.committed = true;
  changed("files");
  cJSON *data = cJSON_CreateObject();
  cJSON_AddStringToObject(data, "path", rules::shown(made, all).c_str());
  ok(res, data, 201);
}

void save_text(Request &req, Response &res) {
  const Roots all = roots();
  std::string real;
  std::string dir;
  std::string name;
  if (!answer(res, rules::resolve_entry(query(req, "path"), &real)) ||
      !answer(res, rules::may_change(real, all)) ||
      !answer(res, rules::split_parent(real, &dir, &name) ? Err::None : Err::BadPath))
    return;
  const uint64_t size = static_cast<uint64_t>(req.content_length);
  if (size > kMaxTextBytes) {
    fail(res, 413, "too_large", "The editor saves up to 1 MiB.");
    return;
  }
  int fd = -1;
  struct stat old {};
  if (!answer(res, tree::open_file(real, &fd, &old)))
    return;
  close(fd);
  if (query(req, "size") != std::to_string(old.st_size) ||
      query(req, "mtime") != std::to_string(old.st_mtime)) {
    fail(res, 409, "changed", "The file changed on the console; open it again.");
    return;
  }
  std::string bytes(static_cast<size_t>(size), '\0');
  if (!read_exact(req, bytes.data(), bytes.size(), res))
    return;
  if (!rules::utf8_text(bytes, false)) {
    fail(res, 400, "not_text", "The editor saves UTF-8 text only.");
    return;
  }
  struct stat dir_st {};
  if (!validate_target(dir, size, all, res, &dir_st))
    return;
  Part part;
  if (!answer(res, tree::open_part(dir, name, &part.path, &part.fd, &part.st, &dir_st)))
    return;
  (void)fchmod(part.fd, old.st_mode & 0777);
  const bool written =
      write_all(part.fd, reinterpret_cast<const uint8_t *>(bytes.data()), bytes.size()) &&
      fsync(part.fd) == 0;
  const int write_error = errno;
  close(part.fd);
  part.fd = -1;
  if (!written) {
    answer(res, rules::from_errno(write_error));
    return;
  }
  const Err replaced = rules::replace_file(part.path, dir, name, old, &dir_st);
  if (replaced == Err::Exists) {
    fail(res, 409, "changed", "The file changed on the console; open it again.");
    return;
  }
  if (!answer(res, replaced))
    return;
  part.committed = true;
  struct stat updated {};
  if (lstat(real.c_str(), &updated) != 0) {
    const int error = errno;
    changed("files");
    answer(res, rules::from_errno(error));
    return;
  }
  changed("files");
  cJSON *data = cJSON_CreateObject();
  cJSON_AddStringToObject(data, "path", rules::shown(real, all).c_str());
  cJSON_AddNumberToObject(data, "size", static_cast<double>(updated.st_size));
  cJSON_AddNumberToObject(data, "mtime", static_cast<double>(updated.st_mtime));
  ok(res, data);
}

void make_folder(Request &req, Response &res) {
  Json body = json_body(req, res);
  if (!body)
    return;
  const Roots all = roots();
  std::string parent;
  std::string name;
  if (!rules::split_parent(onion_cjson::string_item(body.get(), "path", ""), &parent, &name)) {
    answer(res, Err::BadPath);
    return;
  }
  std::string dir;
  struct stat dir_st {};
  if (!answer(res, rules::resolve(parent, &dir)) ||
      !answer(res, rules::may_write_in(dir, all)) ||
      !answer(res, rules::new_name(name) ? Err::None : Err::BadName) ||
      !check_writable_dir(dir, all, res, &dir_st))
    return;
  std::string made;
  if (!answer(res, rules::make_dir(dir, name, rename_on_conflict(body.get()), &made, &dir_st)))
    return;
  changed("files");
  cJSON *data = cJSON_CreateObject();
  cJSON_AddStringToObject(data, "path", rules::shown(made, all).c_str());
  ok(res, data, 201);
}

void rename_entry(Request &req, Response &res) {
  Json body = json_body(req, res);
  if (!body)
    return;
  const Roots all = roots();
  std::string real;
  const std::string name = onion_cjson::string_item(body.get(), "name", "");
  if (!answer(res, rules::resolve_entry(onion_cjson::string_item(body.get(), "path", ""), &real)) ||
      !answer(res, rules::may_change(real, all)) ||
      !answer(res, rules::new_name(name) ? Err::None : Err::BadName))
    return;
  std::string dir;
  std::string old_name;
  struct stat dir_st {};
  if (!answer(res, rules::split_parent(real, &dir, &old_name) ? Err::None : Err::BadPath) ||
      !check_writable_dir(dir, all, res, &dir_st))
    return;
  std::string made = real;
  if (name != old_name) {
    if (!answer(res, rules::move_entry(real, dir, name, rename_on_conflict(body.get()), &made,
                                       &dir_st)))
      return;
    changed("files");
  }
  cJSON *data = cJSON_CreateObject();
  cJSON_AddStringToObject(data, "path", rules::shown(made, all).c_str());
  ok(res, data);
}

struct JobState {
  std::mutex mu;
  bool running = false;
  unsigned id = 0;
  std::string kind;
  std::string state = "idle";
  std::string name;
  std::string error;
  uint64_t done = 0;
  uint64_t total = 0;
  size_t items_done = 0;
  size_t items_total = 0;
  size_t skipped = 0;
  std::vector<std::string> made;
  std::vector<std::string> failed;
  time_t sent = 0;
  std::atomic<bool> cancel{false};
  std::vector<std::string> paths;
  std::string dest;
  dev_t dest_dev = 0;
  ino_t dest_ino = 0;
  bool rename = false;
  std::string target;
  Roots roots;
};

JobState job;

cJSON *job_json() {
  cJSON *out = cJSON_CreateObject();
  cJSON_AddNumberToObject(out, "job", job.id);
  cJSON_AddStringToObject(out, "kind", job.kind.c_str());
  cJSON_AddStringToObject(out, "state", job.state.c_str());
  cJSON_AddBoolToObject(out, "finished", !job.running);
  cJSON_AddNumberToObject(out, "done", static_cast<double>(job.done));
  cJSON_AddNumberToObject(out, "total", static_cast<double>(job.total));
  cJSON_AddStringToObject(out, "unit", job.kind == "delete" ? "items" : "bytes");
  cJSON_AddNumberToObject(out, "items_done", static_cast<double>(job.items_done));
  cJSON_AddNumberToObject(out, "items_total", static_cast<double>(job.items_total));
  cJSON_AddNumberToObject(out, "skipped", static_cast<double>(job.skipped));
  cJSON_AddStringToObject(out, "name", job.name.c_str());
  if (!job.error.empty())
    cJSON_AddStringToObject(out, "error", job.error.c_str());
  cJSON *made = cJSON_AddArrayToObject(out, "made");
  for (const std::string &path : job.made)
    cJSON_AddItemToArray(made, cJSON_CreateString(path.c_str()));
  cJSON *failed = cJSON_AddArrayToObject(out, "failed");
  for (const std::string &path : job.failed)
    cJSON_AddItemToArray(failed, cJSON_CreateString(path.c_str()));
  return out;
}

void send_job_locked(bool force) {
  const time_t now = time(nullptr);
  if (!force && now == job.sent)
    return;
  job.sent = now;
  sse_broadcast("files", onion_cjson::print_owned(job_json()));
}

void add_done(uint64_t count) {
  std::lock_guard<std::mutex> lock(job.mu);
  job.done += count;
  send_job_locked(false);
}

Err dest_now(const Roots &now, struct stat *dest_st) {
  std::string real;
  if (rules::resolve(job.dest, &real) != Err::None || real != job.dest)
    return Err::ReadOnly;
  Err error = rules::may_write_in(job.dest, now);
  if (error == Err::None)
    error = tree::check_dir(job.dest, job.dest_dev, dest_st);
  return error != Err::None
             ? error
             : dest_st->st_ino == job.dest_ino ? Err::None : Err::ReadOnly;
}

Err run_item(const std::string &kind, const std::string &source, uint64_t size, tree::Walk &walk,
             std::string *made, bool *partial) {
  const Roots now = roots();
  const bool copy = kind == "copy";
  std::string dir;
  std::string name;
  std::string real;
  if (!rules::split_parent(source, &dir, &name))
    return Err::BadPath;
  Err error = copy ? rules::resolve(source, &real) : rules::resolve_entry(source, &real);
  if (error != Err::None)
    return error;
  if (real != source)
    return Err::NotFound;
  error = copy ? rules::may_read(real) : rules::may_change(real, now);
  if (error != Err::None)
    return error;
  struct stat parent_st {};
  struct stat st {};
  if (lstat(dir.c_str(), &parent_st) != 0 || lstat(source.c_str(), &st) != 0)
    return rules::from_errno(errno);
  walk.dev = st.st_dev;
  if (kind == "delete") {
    walk.count_removed = true;
    return tree::remove_tree(walk, dir, parent_st, name);
  }
  struct stat dest_st {};
  if ((error = dest_now(now, &dest_st)) != Err::None)
    return error;
  if (!copy && st.st_dev == job.dest_dev) {
    if (!rules::same_folder(dir, &parent_st))
      return Err::NotFound;
    error = rules::move_entry(source, job.dest, name, job.rename, made, &dest_st);
    if (error == Err::None && walk.progress)
      walk.progress(size);
    return error;
  }
  const size_t skipped = walk.skipped;
  error = tree::copy_tree(walk, source, job.dest, dest_st, name, job.rename, made);
  if (error != Err::None && !made->empty()) {
    tree::Walk undo;
    undo.dev = job.dest_dev;
    (void)tree::remove_tree(undo, job.dest, dest_st, base_name(*made));
    made->clear();
  }
  if (error != Err::None || copy)
    return error;
  if (walk.skipped != skipped) {
    *partial = true;
    return Err::None;
  }
  return tree::remove_tree(walk, dir, parent_st, name);
}

Err run_archive(const std::string &kind, const std::vector<std::string> &paths,
                tree::Walk &walk, std::string *made, std::string *why) {
  const Roots now = roots();
  for (const std::string &path : paths) {
    std::string real;
    if (rules::resolve(path, &real) != Err::None || real != path)
      return Err::NotFound;
    if (const Err error = rules::may_read(real); error != Err::None)
      return error;
  }
  struct stat dest_st {};
  if (const Err error = dest_now(now, &dest_st); error != Err::None)
    return error;
  return kind == "zip"
             ? files_zip::zip_tree(walk, paths, job.dest, dest_st, job.target, job.rename, made,
                                   why)
             : files_zip::unzip_tree(walk, paths[0], job.dest, dest_st, job.target, job.rename,
                                     made, why);
}

void *job_thread(void *) {
  std::vector<std::string> paths;
  std::string kind;
  Roots all;
  {
    std::lock_guard<std::mutex> lock(job.mu);
    paths = job.paths;
    kind = job.kind;
    all = job.roots;
  }
  std::vector<uint64_t> sizes;
  uint64_t total = 0;
  uint64_t all_entries = 0;
  uint64_t need = 0;
  bool move_crosses_device = false;
  for (const std::string &path : paths) {
    struct stat st {};
    uint64_t bytes = 0;
    uint64_t entries = 0;
    if (lstat(path.c_str(), &st) == 0)
      tree::measure(path, st.st_dev, &bytes, &entries, kMaxMeasuredEntries, &job.cancel,
                    kind == "zip");
    if (kind == "unzip") {
      files_zip::Plan plan;
      (void)files_zip::plan_file(path, &plan);
      bytes = plan.bytes;
    }
    sizes.push_back(bytes);
    total += kind == "delete" ? entries : bytes;
    all_entries += entries;
    if (kind == "copy" || kind == "zip" || kind == "unzip") {
      need += bytes;
    } else if (kind == "move" && st.st_dev != job.dest_dev) {
      move_crosses_device = true;
      need += bytes;
    }
  }
  {
    std::lock_guard<std::mutex> lock(job.mu);
    job.total = total;
    send_job_locked(true);
  }
  tree::Walk walk;
  walk.cancel = &job.cancel;
  walk.progress = add_done;
  walk.current = [](const std::string &name) {
    std::lock_guard<std::mutex> lock(job.mu);
    job.name = name;
  };
  walk.margin = kind == "delete" || (kind == "move" && !move_crosses_device)
                    ? 0
                    : margin_for(job.dest, all);
  if (all_entries < kMaxMeasuredEntries)
    walk.entries_left = all_entries + kEntryBudgetSlack;
  std::string error;
  if (kind != "delete") {
    struct stat dest_st {};
    Err check = tree::check_dir(job.dest, job.dest_dev, &dest_st);
    if (check == Err::None)
      check = tree::room(job.dest, need, walk.margin);
    if (check != Err::None)
      error = rules::code(check);
  }
  const bool refused = !error.empty();
  const bool archive = kind == "zip" || kind == "unzip";
  for (size_t i = 0; i < (archive ? 1 : paths.size()) && !refused && !job.cancel; ++i) {
    std::string made;
    std::string why;
    bool partial = false;
    const Err error_code = archive ? run_archive(kind, paths, walk, &made, &why)
                                   : run_item(kind, paths[i], sizes[i], walk, &made, &partial);
    std::lock_guard<std::mutex> lock(job.mu);
    job.items_done += archive ? paths.size() : 1;
    job.skipped = walk.skipped;
    if (!made.empty() && error_code == Err::None)
      job.made.push_back(rules::shown(made, all));
    if ((error_code != Err::None || partial) && !job.cancel) {
      if (error.empty())
        error = partial ? "partial" : !why.empty() ? why : rules::code(error_code);
      if (job.failed.size() < kMaxJobFailures)
        job.failed.push_back(rules::shown(paths[i], all));
    }
    if (error_code == Err::NoSpace || error_code == Err::ReadOnly)
      break;
  }
  {
    std::lock_guard<std::mutex> lock(job.mu);
    job.running = false;
    job.state = job.cancel ? "cancelled" : error.empty() ? "ok" : "error";
    job.error = error;
    job.name.clear();
    send_job_locked(true);
  }
  changed("files");
  return nullptr;
}

bool target_dir(const cJSON *body, Response &res, const Roots &all, std::string *dest,
                struct stat *dest_st) {
  if (!answer(res, rules::resolve(onion_cjson::string_item(body, "dest", ""), dest)) ||
      !answer(res, rules::may_write_in(*dest, all)))
    return false;
  if (lstat(dest->c_str(), dest_st) != 0)
    return answer(res, rules::from_errno(errno));
  if (!S_ISDIR(dest_st->st_mode)) {
    fail(res, 400, "bad_path", "The target is not a folder.");
    return false;
  }
  return true;
}

void launch(Response &res, const char *kind, std::vector<std::string> paths,
            const std::string &dest, const struct stat &dest_st, bool rename, const Roots &all,
            const std::string &target = std::string()) {
  cJSON *data = nullptr;
  pthread_t thread;
  int error = 0;
  {
    std::lock_guard<std::mutex> lock(job.mu);
    if (job.running) {
      fail(res, 409, "busy", "Another file job is running; wait or cancel it.");
      return;
    }
    job.running = true;
    ++job.id;
    job.kind = kind;
    job.state = "running";
    job.name.clear();
    job.error.clear();
    job.done = 0;
    job.total = 0;
    job.items_done = 0;
    job.items_total = paths.size();
    job.skipped = 0;
    job.made.clear();
    job.failed.clear();
    job.sent = 0;
    job.cancel = false;
    job.paths = std::move(paths);
    job.dest = dest;
    job.dest_dev = dest_st.st_dev;
    job.dest_ino = dest_st.st_ino;
    job.rename = rename;
    job.target = target;
    job.roots = all;
    data = job_json();
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, 1024 * 1024);
    error = pthread_create(&thread, &attr, job_thread, nullptr);
    pthread_attr_destroy(&attr);
    if (error == 0) {
      send_job_locked(true);
    } else {
      job.running = false;
      job.state = "error";
      job.error = "thread";
    }
  }
  if (error != 0) {
    cJSON_Delete(data);
    fail(res, 500, "thread", "No worker thread could be started.");
    return;
  }
  pthread_detach(thread);
  ok(res, data, 202);
}

void start_job(Request &req, Response &res, const char *kind) {
  Json body = json_body(req, res);
  if (!body)
    return;
  const cJSON *list = paths_array(body.get(), res);
  if (!list)
    return;
  const Roots all = roots();
  const bool del = std::strcmp(kind, "delete") == 0;
  const bool copy = std::strcmp(kind, "copy") == 0;
  const bool rename = rename_on_conflict(body.get());
  std::string dest;
  struct stat dest_st {};
  if (!del && !target_dir(body.get(), res, all, &dest, &dest_st))
    return;
  std::vector<std::string> paths;
  std::set<std::string> seen;
  std::set<std::string> names;
  for (const cJSON *item = list->child; item; item = item->next) {
    if (!cJSON_IsString(item)) {
      answer(res, Err::BadPath);
      return;
    }
    std::string real;
    if (!answer(res, copy ? rules::resolve(item->valuestring, &real)
                          : rules::resolve_entry(item->valuestring, &real)))
      return;
    if (copy ? !may_read(req, res, real, all) : !answer(res, rules::may_change(real, all)))
      return;
    if (!seen.insert(real).second)
      continue;
    std::string parent;
    std::string leaf;
    if (!del && !copy && rules::split_parent(real, &parent, &leaf) && parent == dest)
      continue;
    if (!del) {
      const std::string name = base_name(real);
      if (real == "/" || rules::inside(dest, real) || tree::holds(real, dest)) {
        fail(res, 400, "bad_path", "A folder cannot go into itself.");
        return;
      }
      if (!rename) {
        bool exists = false;
        if (!path_exists(rules::join(dest, name), res, &exists))
          return;
        if (exists || !names.insert(name).second) {
          answer(res, Err::Exists);
          return;
        }
      }
    }
    paths.push_back(real);
  }
  if (paths.empty()) {
    fail(res, 400, "bad_path", "It is already in that folder.");
    return;
  }
  launch(res, kind, std::move(paths), dest, dest_st, rename, all);
}

void start_zip(Request &req, Response &res) {
  Json body = json_body(req, res);
  if (!body)
    return;
  const cJSON *list = paths_array(body.get(), res);
  if (!list)
    return;
  const std::string name = onion_cjson::string_item(body.get(), "name", "");
  const bool rename = rename_on_conflict(body.get());
  const Roots all = roots();
  std::string dest;
  struct stat dest_st {};
  if (!answer(res, rules::new_name(name) ? Err::None : Err::BadName) ||
      !target_dir(body.get(), res, all, &dest, &dest_st))
    return;
  std::vector<std::string> paths;
  std::set<std::string> seen;
  std::set<std::string> names;
  for (const cJSON *item = list->child; item; item = item->next) {
    if (!cJSON_IsString(item)) {
      answer(res, Err::BadPath);
      return;
    }
    std::string real;
    if (!answer(res, rules::resolve(item->valuestring, &real)) ||
        !may_read(req, res, real, all))
      return;
    if (real == "/") {
      fail(res, 400, "bad_path", "The whole console cannot go into a zip.");
      return;
    }
    if (!seen.insert(real).second)
      continue;
    if (!names.insert(base_name(real)).second) {
      fail(res, 400, "bad_path", "Two of the items have the same name; a zip holds one.");
      return;
    }
    paths.push_back(real);
  }
  if (!rename) {
    bool exists = false;
    if (!path_exists(rules::join(dest, name), res, &exists))
      return;
    if (exists) {
      answer(res, Err::Exists);
      return;
    }
  }
  launch(res, "zip", std::move(paths), dest, dest_st, rename, all, name);
}

void start_unzip(Request &req, Response &res) {
  Json body = json_body(req, res);
  if (!body)
    return;
  const bool rename = rename_on_conflict(body.get());
  const Roots all = roots();
  std::string real;
  std::string dest;
  struct stat dest_st {};
  if (!answer(res, rules::resolve(onion_cjson::string_item(body.get(), "path", ""), &real)) ||
      !may_read(req, res, real, all) || !target_dir(body.get(), res, all, &dest, &dest_st))
    return;
  files_zip::Plan plan;
  const Err plan_error = files_zip::plan_file(real, &plan);
  if (plan_error == Err::BadPath && !plan.error.empty()) {
    fail(res, 400, "bad_zip", plan.error.c_str());
    return;
  }
  if (!answer(res, plan_error))
    return;
  std::string name = base_name(real);
  if (const size_t dot = name.find_last_of('.'); dot != std::string::npos && dot > 0)
    name.resize(dot);
  if (!answer(res, rules::new_name(name) ? Err::None : Err::BadName))
    return;
  if (!rename) {
    bool exists = false;
    if (!path_exists(rules::join(dest, name), res, &exists))
      return;
    if (exists) {
      answer(res, Err::Exists);
      return;
    }
  }
  launch(res, "unzip", {real}, dest, dest_st, rename, all, name);
}

void get_job(Request &req, Response &res) {
  std::lock_guard<std::mutex> lock(job.mu);
  uint32_t id = 0;
  if (!task_param(req, res, job.id, &id))
    return;
  ok(res, job_json());
}

void cancel_job(Request &req, Response &res) {
  std::lock_guard<std::mutex> lock(job.mu);
  uint32_t id = 0;
  if (!task_param(req, res, job.id, &id))
    return;
  if (!job.running) {
    fail(res, 409, "not_running", "The job is not running.");
    return;
  }
  job.cancel = true;
  ok(res, job_json(), 202);
}

}

void register_files() {
  constexpr unsigned kDanger = Authed | Mutating | Dangerous;
  route(Method::Get, "/api/v1/files/roots", Authed, get_roots);
  route(Method::Get, "/api/v1/files/list", Authed, list_directory);
  route(Method::Get, "/api/v1/files/stat", Authed, stat_path);
  route(Method::Get, "/api/v1/files/download", Authed, download);
  route(Method::Get, "/api/v1/files/text", Authed, text);
  route(Method::Get, "/api/v1/files/search", Authed, search);
  route(Method::Post, "/api/v1/files/upload", kDanger | Streamed | Large | Empty, upload);
  route(Method::Post, "/api/v1/files/text", kDanger | Streamed | Empty, save_text);
  route(Method::Post, "/api/v1/files/mkdir", kDanger, make_folder);
  route(Method::Post, "/api/v1/files/rename", kDanger, rename_entry);
  route(Method::Post, "/api/v1/files/copy", kDanger,
        [](Request &req, Response &res) { start_job(req, res, "copy"); });
  route(Method::Post, "/api/v1/files/move", kDanger,
        [](Request &req, Response &res) { start_job(req, res, "move"); });
  route(Method::Post, "/api/v1/files/delete", kDanger,
        [](Request &req, Response &res) { start_job(req, res, "delete"); });
  route(Method::Post, "/api/v1/files/zip", kDanger, start_zip);
  route(Method::Post, "/api/v1/files/unzip", kDanger, start_unzip);
  route(Method::Get, "/api/v1/files/jobs/{id}", Authed, get_job);
  route(Method::Delete, "/api/v1/files/jobs/{id}", Authed | Mutating, cancel_job);
}

}
