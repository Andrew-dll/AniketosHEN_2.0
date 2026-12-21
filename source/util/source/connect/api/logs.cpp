#include "api_common.hpp"
#include "connect/api.hpp"
#include "connect/payload_rules.hpp"

#include <aniketos/distribution.h>
#include <aniketos/report.h>

#include <cerrno>
#include <cstdint>
#include <cstdlib>
#include <fcntl.h>
#include <string>
#include <sys/stat.h>
#include <unistd.h>

namespace web::api {
namespace {

constexpr long kDefaultTail = 64 * 1024;
constexpr long kMaxTail = 256 * 1024;

struct LogFile {
  const char *name;
  const char *path;
};

constexpr LogFile kLogFiles[] = {
    {"hen", ANIKETOS_DIST_LOG_PATH},
    {"crash", ANIKETOS_DIST_CRASH_LOG_PATH},
    {"util", ANIKETOS_DIST_UTIL_LOG_PATH},
    {"util_crash", ANIKETOS_DIST_UTIL_CRASH_LOG_PATH},
    {"shellui", ANIKETOS_DIST_SHELLUI_LOG_PATH},
};

const LogFile *find_log(const std::string &name) {
  for (const LogFile &log : kLogFiles) {
    if (name == log.name)
      return &log;
  }
  return nullptr;
}

bool parse_tail(const std::string &text, long *tail) {
  if (text.empty())
    return false;
  for (const char c : text) {
    if (c < '0' || c > '9')
      return false;
  }
  char *end = nullptr;
  const long value = std::strtol(text.c_str(), &end, 10);
  if (*end != '\0' || value < 1 || value > kMaxTail)
    return false;
  *tail = value;
  return true;
}

void list_logs(Request &, Response &res) {
  cJSON *data = cJSON_CreateArray();
  for (const LogFile &log : kLogFiles) {
    struct stat st {};
    if (stat(log.path, &st) != 0 || !S_ISREG(st.st_mode))
      continue;
    cJSON *item = cJSON_CreateObject();
    cJSON_AddStringToObject(item, "name", log.name);
    cJSON_AddNumberToObject(item, "size", static_cast<double>(st.st_size));
    cJSON_AddNumberToObject(item, "modified", static_cast<double>(st.st_mtime));
    cJSON_AddItemToArray(data, item);
  }
  ok(res, data);
}

void get_log(Request &req, Response &res) {
  const auto name_param = req.params.find("name");
  const LogFile *log =
      name_param == req.params.end() ? nullptr : find_log(name_param->second);
  if (!log) {
    fail(res, 404, "not_found", "No such log.");
    return;
  }
  long tail = kDefaultTail;
  if (const auto query = req.query.find("tail"); query != req.query.end()) {
    if (!parse_tail(query->second, &tail)) {
      fail(res, 400, "invalid_tail", "tail is 1 to 262144 bytes.");
      return;
    }
  }
  const int fd = open(log->path, O_RDONLY);
  struct stat st {};
  if (fd < 0 || fstat(fd, &st) != 0 || !S_ISREG(st.st_mode)) {
    if (fd >= 0)
      close(fd);
    fail(res, 404, "not_found", "This log does not exist yet.");
    return;
  }
  const uint64_t size = static_cast<uint64_t>(st.st_size);
  const uint64_t from = payload_rules::tail_offset(size, static_cast<uint64_t>(tail));
  std::string raw(static_cast<size_t>(size - from), '\0');
  size_t done = 0;
  while (done < raw.size()) {
    const ssize_t got = pread(fd, raw.data() + done, raw.size() - done,
                              static_cast<off_t>(from + done));
    if (got < 0 && errno == EINTR)
      continue;
    if (got <= 0)
      break;
    done += static_cast<size_t>(got);
  }
  close(fd);
  raw.resize(done);
  if (from > 0) {
    const size_t newline = raw.find('\n');
    if (newline != std::string::npos)
      raw.erase(0, newline + 1);
  }
  std::string text(raw.size() * 4 + 256, '\0');
  text.resize(aniketos_report_sanitize(raw.data(), raw.size(), text.data(),
                                       text.size(), nullptr));
  cJSON *data = cJSON_CreateObject();
  cJSON_AddStringToObject(data, "name", log->name);
  cJSON_AddNumberToObject(data, "size", static_cast<double>(size));
  cJSON_AddBoolToObject(data, "truncated", from > 0);
  cJSON_AddStringToObject(data, "text", text.c_str());
  ok(res, data);
}

}

void register_logs() {
  route(Method::Get, "/api/v1/logs", Authed, list_logs);
  route(Method::Get, "/api/v1/logs/{name}", Authed, get_log);
}

}
