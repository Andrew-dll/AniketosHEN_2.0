/*
Copyright (C) 2026 ItsJokerZz

This program is free software; you can redistribute it and/or modify it
under the terms of the GNU General Public License as published by the
Free Software Foundation; either version 3, or (at your option) any
later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program; see the file COPYING. If not, see
<http://www.gnu.org/licenses/>.
*/

#include "aniketos_backend/aniketos_backend_compat.hpp"
#include "aniketos_backend/aniketos_package.hpp"
#include "aniketos_package_ui_html.inc"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <fcntl.h>
#include <memory>
#include <mutex>
#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>
#include <string>
#include <strings.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>
#include <utility>
#include <vector>

namespace aniketos::daemon::backend {

constexpr uint16_t kServerPort = kPkgServerPort;
constexpr size_t kMaxTargetLength = 1023;
constexpr size_t kMaxUploadNameLength = 200;
constexpr size_t kMaxTextBodyLength = 8192;
constexpr size_t kMaxHeaderBytes = 65536;
constexpr size_t kUploadBufferSize = 1u << 20;
constexpr uint64_t kUploadReportInterval = 4ull << 20;

std::atomic_bool stopping{true};
static std::atomic_int active_upload_threads{0};

static std::string json_escape(const std::string &text) {
  std::string escaped;
  escaped.reserve(text.size() + 8);

  for (unsigned char c : text) {
    switch (c) {
    case '"':
      escaped += "\\\"";
      break;

    case '\\':
      escaped += "\\\\";
      break;

    case '\n':
      escaped += "\\n";
      break;

    case '\r':
      escaped += "\\r";
      break;

    case '\t':
      escaped += "\\t";
      break;

    default:
      if (c < 0x20) {
        char encoded[8];
        snprintf(encoded, sizeof(encoded), "\\u%04x", static_cast<unsigned>(c));
        escaped += encoded;
      } else {
        escaped += static_cast<char>(c);
      }
    }
  }

  return escaped;
}

static int hex_digit_value(char c) {
  if (c >= '0' && c <= '9')
    return c - '0';

  if (c >= 'a' && c <= 'f')
    return c - 'a' + 10;

  if (c >= 'A' && c <= 'F')
    return c - 'A' + 10;

  return -1;
}

static std::string url_decode(const std::string &text) {
  std::string decoded;
  decoded.reserve(text.size());

  for (size_t i = 0; i < text.size(); i++) {
    if (text[i] == '%' && i + 2 < text.size()) {
      const int high = hex_digit_value(text[i + 1]);
      const int low = hex_digit_value(text[i + 2]);

      if (high >= 0 && low >= 0) {
        decoded += static_cast<char>((high << 4) | low);
        i += 2;
        continue;
      }
    }

    decoded += text[i];
  }

  return decoded;
}

static std::string query_parameter(const std::string &query,
                                   const std::string &key) {
  size_t position = 0;

  while (position < query.size()) {
    const size_t ampersand = query.find('&', position);
    const size_t pair_end =
        ampersand == std::string::npos ? query.size() : ampersand;
    const size_t equals = query.find('=', position);

    if (equals != std::string::npos && equals < pair_end &&
        query.compare(position, equals - position, key) == 0)
      return url_decode(query.substr(equals + 1, pair_end - equals - 1));

    if (ampersand == std::string::npos)
      break;

    position = ampersand + 1;
  }

  return "";
}

bool remote_target(const std::string &target) {
  return target.starts_with("http://") || target.starts_with("https://");
}

bool valid_target(const std::string &target) {
  if (target.empty() || target.size() > kMaxTargetLength)
    return false;

  for (unsigned char c : target)
    if (c < 32 || c == 127)
      return false;

  if (remote_target(target))
    return target.find(' ') == std::string::npos && target.size() > 8;

  return target[0] == '/' && target.size() > 4 &&
         !strcasecmp(target.c_str() + target.size() - 4, ".pkg");
}

static std::string upload_file_name(const std::string &requested) {
  const std::string name =
      requested.substr(requested.find_last_of("/\\") + 1);

  if (name.empty() || name.size() > kMaxUploadNameLength || name[0] == '.' ||
      !valid_target(std::string(kPkgsDir) + name))
    return "";

  return name;
}

static bool delete_uploaded_package_enabled() {
  return config_enabled("pkg.delete_after");
}

bool is_pkg_handoff(const std::string &raw) {
  const size_t start = raw.find_first_not_of(" \t\r\n");

  if (start == std::string::npos)
    return false;

  return raw[start] == '{' || raw.compare(start, 7, "http://") == 0 ||
         raw.compare(start, 8, "https://") == 0;
}

static std::string extract_package_url(const std::string &raw) {
  std::string body = raw;
  const size_t header_end = body.find("\r\n\r\n");

  if (header_end != std::string::npos)
    body = body.substr(header_end + 4);

  const size_t terminator = body.find('\0');

  if (terminator != std::string::npos)
    body.resize(terminator);

  body = trim_text(body);

  if (body.empty())
    return "";

  const size_t url_key = body.find("\"url\"");

  if (url_key != std::string::npos) {
    const size_t colon = body.find(':', url_key + 5);

    if (colon != std::string::npos) {
      const size_t open_quote = body.find('"', colon + 1);

      if (open_quote != std::string::npos) {
        const size_t close_quote = body.find('"', open_quote + 1);

        if (close_quote != std::string::npos)
          return trim_text(
              body.substr(open_quote + 1, close_quote - open_quote - 1));
      }
    }
  }

  if (body.front() == '{') {
    const size_t closing = body.rfind('}');

    if (closing != std::string::npos && closing > 0)
      body = body.substr(1, closing - 1);

    body = trim_text(body);

    if (!body.empty() && body.front() == '"')
      body.erase(body.begin());

    if (!body.empty() && body.back() == '"')
      body.pop_back();

    return trim_text(body);
  }

  return body;
}

static const char *queue_state_name(QState state) {
  switch (state) {
  case QState::Waiting:
    return "waiting";

  case QState::Paused:
    return "paused";

  case QState::Uploading:
    return "uploading";

  case QState::Installing:
    return "installing";

  case QState::Done:
    return "done";

  case QState::Error:
    return "error";
  }

  return "waiting";
}

struct QueueItem {
  int id = 0;
  std::string label;
  std::string target;
  std::string local_path;
  bool is_upload = false;
  QState state = QState::Waiting;
  uint64_t sent = 0;
  uint64_t size = 0;
  double pct = 0;
  std::string msg;
  bool cancel_requested = false;
  bool pause_requested = false;
  bool upload_completed = false;
};

static std::mutex queue_mutex;
static std::vector<QueueItem> queue_items;
static int next_item_id = 1;

using QueueLock = std::lock_guard<std::mutex>;

static bool is_finished_state(QState state) {
  return state == QState::Done || state == QState::Error;
}

static int add_queue_item(const std::string &label, const std::string &target,
                          QState state, bool is_upload,
                          const std::string &local_path, uint64_t size) {
  QueueLock lock(queue_mutex);
  QueueItem item;

  item.id = next_item_id++;
  item.label = label.empty() ? target : label;
  item.target = target;
  item.local_path = local_path;
  item.is_upload = is_upload;
  item.state = state;
  item.size = size;
  queue_items.push_back(item);

  return item.id;
}

static QueueItem *find_queue_item_locked(int id) {
  for (QueueItem &item : queue_items)
    if (item.id == id)
      return &item;

  return nullptr;
}

static void erase_queue_item_locked(QueueItem *item) {
  queue_items.erase(queue_items.begin() + (item - queue_items.data()));
}

bool item_exists(int id) {
  QueueLock lock(queue_mutex);

  return find_queue_item_locked(id) != nullptr;
}

static bool item_missing_or_cancelled(int id) {
  QueueLock lock(queue_mutex);
  QueueItem *item = find_queue_item_locked(id);

  return !item || item->cancel_requested;
}

static void set_upload_sent(int id, uint64_t sent) {
  QueueLock lock(queue_mutex);

  if (QueueItem *item = find_queue_item_locked(id))
    item->sent = sent;
}

static bool complete_upload(int id) {
  QueueLock lock(queue_mutex);
  QueueItem *item = find_queue_item_locked(id);

  if (!item || item->cancel_requested) {
    if (item)
      erase_queue_item_locked(item);

    return false;
  }

  item->upload_completed = true;
  item->state = QState::Waiting;

  return true;
}

void set_state(int id, QState state, const std::string &msg) {
  QueueLock lock(queue_mutex);
  QueueItem *item = find_queue_item_locked(id);

  if (!item)
    return;

  if (item->cancel_requested && is_finished_state(state)) {
    erase_queue_item_locked(item);
    return;
  }

  item->state = state;

  if (!msg.empty())
    item->msg = msg;

  if (state == QState::Done)
    item->pct = 100;
}

void set_pct(int id, double pct) {
  QueueLock lock(queue_mutex);

  if (QueueItem *item = find_queue_item_locked(id))
    item->pct = pct;
}

static std::string serialize_queue_state() {
  QueueLock lock(queue_mutex);
  std::string json = "{\"deleteAfter\":";

  json += delete_uploaded_package_enabled() ? "true" : "false";
  json += ",\"items\":[";

  for (size_t i = 0; i < queue_items.size(); i++) {
    const QueueItem &item = queue_items[i];
    char percent[32];

    snprintf(percent, sizeof(percent), "%.1f", item.pct);

    if (i)
      json += ',';

    json += "{\"id\":" + std::to_string(item.id);
    json += ",\"label\":\"" + json_escape(item.label) + "\"";
    json += ",\"target\":\"" + json_escape(item.target) + "\"";
    json += ",\"state\":\"" + std::string(queue_state_name(item.state)) + "\"";
    json += ",\"sent\":" + std::to_string(item.sent);
    json += ",\"size\":" + std::to_string(item.size);
    json += ",\"pct\":" + std::string(percent);
    const bool retryable =
        item.state == QState::Error &&
        (!item.is_upload ||
         (item.upload_completed && !item.local_path.empty() &&
          path_exists(item.local_path.c_str())));
    json += ",\"retryable\":";
    json += retryable ? "true" : "false";
    json += ",\"msg\":\"" + json_escape(item.msg) + "\"}";
  }

  json += "]}";

  return json;
}

static std::string sanitize_status_field(const std::string &text) {
  std::string field = text;

  for (char &c : field)
    if (c == '\t' || c == '\n' || c == '\r')
      c = ' ';

  return field;
}

std::string pkg_queue_status() {
  QueueLock lock(queue_mutex);
  std::string status;

  for (const QueueItem &item : queue_items) {
    double progress = item.pct;

    if (item.state == QState::Uploading && item.size)
      progress = static_cast<double>(item.sent) /
                 static_cast<double>(item.size) * 100.0;

    char percent[32];
    snprintf(percent, sizeof(percent), "%.1f", progress);

    status += queue_state_name(item.state);
    status += '\t';
    status += percent;
    status += '\t';
    status += sanitize_status_field(item.target);
    status += '\t';
    status += sanitize_status_field(item.msg);
    status += '\n';
  }

  return status;
}

void remove_item(int id) {
  std::string cleanup;
  {
    QueueLock lock(queue_mutex);

    if (QueueItem *item = find_queue_item_locked(id)) {
      if (item->is_upload && item->state != QState::Done &&
          !item->local_path.empty())
        cleanup = item->local_path;
      erase_queue_item_locked(item);
    }
  }
  if (!cleanup.empty())
    (void)unlink(cleanup.c_str());
}

void clear_cancel_request(int id) {
  QueueLock lock(queue_mutex);
  if (QueueItem *item = find_queue_item_locked(id))
    item->cancel_requested = false;
}

static bool requeue_item_locked(QueueItem &item) {
  if (item.is_upload &&
      (!item.upload_completed || item.local_path.empty() ||
       !path_exists(item.local_path.c_str())))
    return false;

  item.state = QState::Waiting;
  item.sent = 0;
  item.pct = 0;
  item.msg.clear();
  item.cancel_requested = false;
  item.pause_requested = false;

  return true;
}

static bool retry_queue_item(int id) {
  QueueLock lock(queue_mutex);
  QueueItem *item = find_queue_item_locked(id);

  if (!item || !is_finished_state(item->state))
    return false;

  return requeue_item_locked(*item);
}

static void pause_queue_item(int id) {
  QueueLock lock(queue_mutex);
  QueueItem *item = find_queue_item_locked(id);

  if (!item)
    return;

  if (item->state == QState::Waiting)
    item->state = QState::Paused;
  else if (item->state == QState::Installing)
    item->pause_requested = true;
}

static void resume_queue_item(int id) {
  QueueLock lock(queue_mutex);
  QueueItem *item = find_queue_item_locked(id);

  if (!item)
    return;

  const bool paused_in_installer = item->pause_requested;

  item->pause_requested = false;

  if (item->state == QState::Paused) {
    if (!paused_in_installer)
      item->state = QState::Waiting;
    else
      item->msg.clear();
  }
}

static bool is_item_active(const QueueItem &item) {
  return item.state == QState::Uploading ||
         item.state == QState::Installing ||
         (item.state == QState::Paused && item.pause_requested);
}

static void request_cancel_locked(QueueItem &item) {
  item.cancel_requested = true;
  item.msg = "Cancelling...";
}

static bool cancel_queue_item(int id) {
  std::string cleanup;
  {
    QueueLock lock(queue_mutex);
    QueueItem *item = find_queue_item_locked(id);

    if (!item)
      return false;

    if (is_item_active(*item)) {
      request_cancel_locked(*item);
      return false;
    }

    if (item->is_upload && item->state != QState::Done &&
        !item->local_path.empty())
      cleanup = item->local_path;
    erase_queue_item_locked(item);
  }
  if (!cleanup.empty())
    (void)unlink(cleanup.c_str());
  return true;
}

static void drop_item_locked(std::vector<QueueItem>::iterator &item) {
  if (is_item_active(*item)) {
    request_cancel_locked(*item);
    ++item;
    return;
  }

  item = queue_items.erase(item);
}

bool pkg_queue_remove(const std::string &target) {
  QueueLock lock(queue_mutex);

  for (auto item = queue_items.begin(); item != queue_items.end(); ++item) {
    if (item->target != target)
      continue;

    drop_item_locked(item);

    return true;
  }

  return false;
}

size_t pkg_queue_clear() {
  QueueLock lock(queue_mutex);
  const size_t count = queue_items.size();

  for (auto item = queue_items.begin(); item != queue_items.end();)
    drop_item_locked(item);

  return count;
}

void item_requests(int id, bool *cancel, bool *pause) {
  QueueLock lock(queue_mutex);

  *cancel = false;
  *pause = false;

  if (QueueItem *item = find_queue_item_locked(id)) {
    *cancel = item->cancel_requested;
    *pause = item->pause_requested;
  }
}

static void clear_finished_items() {
  std::vector<std::string> cleanup;
  {
    QueueLock lock(queue_mutex);

    for (auto item = queue_items.begin(); item != queue_items.end();) {
      if (!is_finished_state(item->state)) {
        ++item;
        continue;
      }
      if (item->is_upload && item->state != QState::Done &&
          !item->local_path.empty())
        cleanup.push_back(item->local_path);
      item = queue_items.erase(item);
    }
  }
  for (const std::string &path : cleanup)
    (void)unlink(path.c_str());
}

bool wait_while_paused(int id) {
  while (item_exists(id) && !stopping) {
    bool cancel = false, pause = false;

    item_requests(id, &cancel, &pause);

    if (cancel)
      return false;

    if (!pause)
      return true;

    sleep(1);
  }

  return false;
}

static void *install_worker_thread(void *) {
  while (!stopping) {
    int id = -1;
    std::string target, label, local_path;
    bool is_upload = false;

    {
      QueueLock lock(queue_mutex);

      for (QueueItem &item : queue_items) {
        if (item.state == QState::Waiting) {
          item.state = QState::Installing;
          id = item.id;
          target = item.target;
          label = item.label;
          local_path = item.local_path;
          is_upload = item.is_upload;
          break;
        }
      }
    }

    if (id == -1) {
      sleep(1);
      continue;
    }

    const bool finished = run_install(id, target, label);

    if (finished && is_upload && !local_path.empty() &&
        delete_uploaded_package_enabled()) {
      remove(local_path.c_str());
    }
  }

  return nullptr;
}

bool install_pkg(const std::string &target, bool *already_queued,
                 std::string *message) {
  auto set_message = [&](const char *text) {
    if (message)
      *message = text;
  };

  if (already_queued)
    *already_queued = false;

  if (!valid_target(target)) {
    set_message("Expected an absolute .pkg path or an http(s) link");
    return false;
  }

  {
    QueueLock lock(queue_mutex);

    for (QueueItem &item : queue_items) {
      if (item.target != target)
        continue;

      if (!is_finished_state(item.state)) {
        if (already_queued)
          *already_queued = true;

        set_message("Already queued");

        return true;
      }

      if (!requeue_item_locked(item)) {
        set_message("The uploaded file is no longer on the console");
        return false;
      }

      set_message("Queued");

      return true;
    }
  }

  add_queue_item(base_name(target), target, QState::Waiting, false, "", 0);
  set_message("Queued");

  return true;
}

size_t install_pkgs_in(std::string folder, size_t *found) {
  while (folder.size() > 1 && folder.back() == '/')
    folder.pop_back();

  if (folder.empty() || folder.back() != '/')
    folder += '/';

  const std::string list = find_packages(), own = kPkgsDir;
  size_t seen = 0, queued = 0;

  for (size_t position = 0; position < list.size();) {
    size_t end = list.find('\n', position);

    if (end == std::string::npos)
      end = list.size();

    const size_t tab = list.find('\t', position);
    const std::string path =
        list.substr(position, std::min(end, tab) - position);

    position = end + 1;

    if (!path.starts_with(folder) ||
        (folder.size() < own.size() && path.starts_with(own)))
      continue;

    seen++;

    bool done = false;

    {
      QueueLock lock(queue_mutex);

      for (const QueueItem &item : queue_items)
        done |= item.target == path && item.state == QState::Done;
    }

    bool already = false;

    if (!done && install_pkg(path, &already) && !already)
      queued++;
  }

  if (found)
    *found = seen;

  return queued;
}

static const char *http_status_text(int code) {
  switch (code) {
  case 200:
    return "OK";

  case 403:
    return "Forbidden";

  case 404:
    return "Not Found";

  case 405:
    return "Method Not Allowed";

  default:
    return "Bad Request";
  }
}

static void send_http_response(int connection, int code,
                               const char *content_type,
                               const std::string &body) {
  char header[256];
  const int length = snprintf(header, sizeof(header),
                              "HTTP/1.1 %d %s\r\n"
                              "Content-Type: %s\r\n"
                              "Content-Length: %zu\r\n"
                              "Cache-Control: no-store\r\n"
                              "Connection: close\r\n\r\n",
                              code, http_status_text(code), content_type,
                              body.size());

  const size_t header_size =
      length > 0 ? std::min(static_cast<size_t>(length), sizeof(header) - 1)
                 : 0;

  send_all(connection, header, header_size);
  send_all(connection, body.data(), body.size());
}

static void send_http_error(int connection, int code,
                            const std::string &error) {
  send_http_response(connection, code, "application/json",
                     "{\"status\":\"fail\",\"error\":\"" + json_escape(error) +
                         "\"}");
}

bool handle_pkg_handoff(int fd, const std::string &raw) {
  const bool accepted = install_pkg(extract_package_url(raw));

  send_http_response(fd, 200, "application/json",
                     accepted ? "{ \"res\" : \"0\" }" : "{ \"res\" : \"1\" }");

  return accepted;
}

static const char *const http_methods[] = {"GET",    "POST", "HEAD",
                                           "PUT",    "OPTIONS", "DELETE"};

static bool starts_with_http_method(const std::string &data) {
  for (const char *method : http_methods) {
    const size_t length = strlen(method);

    if (data.size() > length && data.compare(0, length, method) == 0 &&
        data[length] == ' ')
      return true;
  }

  return false;
}

static bool is_http_method_prefix(const std::string &data) {
  for (const char *method : http_methods) {
    const size_t length = strlen(method);

    if (data.size() <= length &&
        memcmp(data.data(), method, data.size()) == 0)
      return true;
  }

  return false;
}

static std::string request_header_value(const std::string &headers,
                                        const char *name) {
  std::string lower = headers;

  for (char &c : lower)
    c = static_cast<char>(tolower(static_cast<unsigned char>(c)));

  const std::string key = std::string("\r\n") + name + ":";
  size_t position = lower.find(key);

  if (position == std::string::npos)
    return "";

  position += key.size();

  const size_t end = headers.find("\r\n", position);
  const size_t length =
      end == std::string::npos ? std::string::npos : end - position;

  return trim_text(headers.substr(position, length));
}

static bool parse_content_length(const std::string &text, uint64_t &length) {
  if (text.empty()) {
    length = 0;
    return true;
  }

  uint64_t value = 0;

  for (char c : text) {
    if (c < '0' || c > '9')
      return false;

    const uint64_t digit = static_cast<uint64_t>(c - '0');

    if (value > (UINT64_MAX - digit) / 10)
      return false;

    value = value * 10 + digit;
  }

  length = value;

  return true;
}

struct HttpRequest {
  std::string method, path, query, origin, host, body;
  uint64_t length = 0;
};

static std::string json_string_field(const std::string &body,
                                     const char *key) {
  size_t position = body.find(std::string("\"") + key + "\"");

  if (position == std::string::npos)
    return "";

  position = body.find(':', position);

  if (position == std::string::npos)
    return "";

  position = body.find('"', position);

  if (position == std::string::npos)
    return "";

  std::string value;

  for (size_t i = position + 1; i < body.size(); ++i) {
    char c = body[i];

    if (c == '"')
      return value;

    if (c != '\\' || i + 1 >= body.size()) {
      value += c;
      continue;
    }

    c = body[++i];

    if (c == 'n')
      value += '\n';
    else if (c == 't')
      value += '\t';
    else if (c == 'r')
      value += '\r';
    else if (c == 'b')
      value += '\b';
    else if (c == 'f')
      value += '\f';
    else if (c == 'u' && i + 4 < body.size()) {
      const unsigned code = static_cast<unsigned>(
          strtoul(body.substr(i + 1, 4).c_str(), nullptr, 16));

      i += 4;

      if (code < 0x80) {
        value += static_cast<char>(code);
      } else if (code < 0x800) {
        value += static_cast<char>(0xC0 | (code >> 6));
        value += static_cast<char>(0x80 | (code & 0x3F));
      } else {
        value += static_cast<char>(0xE0 | (code >> 12));
        value += static_cast<char>(0x80 | ((code >> 6) & 0x3F));
        value += static_cast<char>(0x80 | (code & 0x3F));
      }
    } else {
      value += c;
    }
  }

  return "";
}

static void read_request_body(int connection, HttpRequest &request,
                              size_t limit) {
  while (request.body.size() < request.length &&
         request.body.size() < limit) {
    char buffer[4096];
    const uint64_t remaining_body = request.length - request.body.size();
    const size_t remaining_limit = limit - request.body.size();
    size_t chunk = std::min<size_t>(sizeof(buffer), remaining_limit);

    if (remaining_body < chunk)
      chunk = static_cast<size_t>(remaining_body);

    const ssize_t received = recv(connection, buffer, chunk, 0);

    if (received <= 0)
      break;

    request.body.append(buffer, static_cast<size_t>(received));
  }
}

struct UploadTask {
  int connection;
  int item_id;
  std::string path;
  std::string prefix;
  uint64_t size;
};

static void *upload_worker_thread(void *argument) {
  std::unique_ptr<UploadTask> task(static_cast<UploadTask *>(argument));
  const std::string part_path = task->path + ".part";
  std::string error;

  mkdir(kPkgsDir, 0777);

  const int output =
      open(part_path.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0777);

  if (output < 0)
    error = "Cannot create the package file: " + std::string(strerror(errno));

  auto write_chunk = [&](const char *data, size_t count) {
    if (write_all(output, data, count))
      return true;

    error = "Cannot write the package: " + std::string(strerror(errno));

    return false;
  };

  uint64_t received = 0;

  if (error.empty() && !task->prefix.empty() &&
      write_chunk(task->prefix.data(), task->prefix.size()))
    received = task->prefix.size();

  set_upload_sent(task->item_id, received);

  std::vector<char> buffer(kUploadBufferSize);
  uint64_t next_report = received + kUploadReportInterval;
  time_t last_activity = time(nullptr);

  while (error.empty() && received < task->size) {
    if (stopping) {
      error = "The package service is stopping";
      break;
    }

    if (item_missing_or_cancelled(task->item_id)) {
      error = "Upload stopped";
      break;
    }

    pollfd descriptor{task->connection, POLLIN, 0};
    const int ready = poll(&descriptor, 1, 250);

    if (ready < 0 && errno == EINTR)
      continue;

    if (ready < 0) {
      error = "Connection error: " + std::string(strerror(errno));
      break;
    }

    if (!ready) {
      if (time(nullptr) - last_activity > 30)
        error = "Upload stalled";
      else if (item_missing_or_cancelled(task->item_id))
        error = "Upload stopped";

      continue;
    }

    const size_t want = static_cast<size_t>(
        std::min<uint64_t>(buffer.size(), task->size - received));
    const ssize_t count = recv(task->connection, buffer.data(), want, 0);

    if (count < 0 && errno == EINTR)
      continue;

    if (count <= 0) {
      error = "Upload interrupted";
      break;
    }

    if (!write_chunk(buffer.data(), static_cast<size_t>(count)))
      break;

    received += static_cast<uint64_t>(count);
    last_activity = time(nullptr);

    if (received >= next_report) {
      if (item_missing_or_cancelled(task->item_id)) {
        error = "Upload stopped";
        break;
      }

      set_upload_sent(task->item_id, received);
      next_report = received + kUploadReportInterval;
    }
  }

  set_upload_sent(task->item_id, received);

  if (output >= 0) {
    if (close(output) && error.empty()) {
      const int close_errno = errno;
      error = "Cannot finish the package file: " +
              std::string(strerror(close_errno));
    }
  }

  if (error.empty() && rename(part_path.c_str(), task->path.c_str()))
    error = "Cannot store the package: " + std::string(strerror(errno));

  if (error.empty()) {
    if (!complete_upload(task->item_id))
      unlink(task->path.c_str());
  } else {
    unlink(part_path.c_str());
    set_state(task->item_id, QState::Error, error);
  }

  send_http_response(task->connection, 200, "application/json",
                     serialize_queue_state());
  close(task->connection);
  --active_upload_threads;

  return nullptr;
}

static bool start_upload(int connection, HttpRequest &request) {
  const std::string name =
      upload_file_name(query_parameter(request.query, "name"));

  if (name.empty()) {
    send_http_error(connection, 400,
                    "Expected ?name= with a file name ending in .pkg");
    return false;
  }

  if (!request.length) {
    send_http_error(connection, 400,
                    "Expected the package as the request body");
    return false;
  }

  const std::string full_path = std::string(kPkgsDir) + name;
  bool upload_in_progress = false;

  {
    QueueLock lock(queue_mutex);

    for (auto item = queue_items.begin(); item != queue_items.end();) {
      if (item->target != full_path) {
        ++item;
        continue;
      }

      if (!is_finished_state(item->state)) {
        upload_in_progress = true;
        break;
      }

      item = queue_items.erase(item);
    }
  }

  if (upload_in_progress) {
    send_http_error(connection, 400,
                    name + " is still in the queue; wait for it to finish");
    return false;
  }

  const int item_id = add_queue_item(name, full_path, QState::Uploading, true,
                                     full_path, request.length);
  std::unique_ptr<UploadTask> task(new UploadTask{
      connection, item_id, full_path, std::move(request.body), request.length});
  pthread_t thread;

  ++active_upload_threads;

  if (pthread_create(&thread, nullptr, upload_worker_thread, task.get())) {
    --active_upload_threads;
    set_state(item_id, QState::Error, "Upload failed");
    send_http_error(connection, 400, "Cannot start the upload");

    return false;
  }

  task.release();
  pthread_detach(thread);

  return true;
}

static bool serve_http_request(int connection, HttpRequest &request) {
  if (request.method == "GET" && request.path == "/") {
    send_http_response(connection, 200, "text/html; charset=utf-8",
                       std::string(kIndexHtml, sizeof(kIndexHtml) - 1));
    return true;
  }

  if (request.path == "/state") {
    send_http_response(connection, 200, "application/json",
                       serialize_queue_state());
    return true;
  }

  if (!request.origin.empty() && request.origin != "http://" + request.host) {
    send_http_error(connection, 403, "Cross-origin request rejected");
    return true;
  }

  if (request.method != "POST") {
    send_http_error(connection, 405, "This request must be a POST");
    return true;
  }

  const int item_id = atoi(query_parameter(request.query, "id").c_str());

  if (request.path == "/clear") {
    clear_finished_items();
  } else if (request.path == "/toggle-delete") {
    toggle_config("pkg.delete_after");
  } else if (request.path == "/remove") {
    cancel_queue_item(item_id);
  } else if (request.path == "/retry") {
    retry_queue_item(item_id);
  } else if (request.path == "/pause") {
    pause_queue_item(item_id);
  } else if (request.path == "/resume") {
    resume_queue_item(item_id);
  } else if (request.path == "/cancel") {
    cancel_queue_item(item_id);
  } else if (request.path == "/add") {
    read_request_body(connection, request, kMaxTextBodyLength);

    std::string message;

    if (!install_pkg(trim_text(request.body), nullptr, &message)) {
      send_http_error(connection, 400, message);
      return true;
    }
  } else if (request.path == "/upload") {
    return !start_upload(connection, request);
  } else if (request.path == "/api/install") {
    read_request_body(connection, request, kMaxTextBodyLength);

    std::string target = json_string_field(request.body, "target");

    if (target.empty())
      target = json_string_field(request.body, "packages");

    std::string message;
    bool already_queued = false;

    if (install_pkg(target, &already_queued, &message))
      send_http_response(connection, 200, "application/json",
                         "{\"status\":\"success\",\"message\":\"" +
                             json_escape(message) + "\",\"already_queued\":" +
                             (already_queued ? "true" : "false") + "}");
    else
      send_http_error(connection, 400, message);

    return true;
  } else {
    send_http_response(connection, 404, "text/plain", "not found");
    return true;
  }

  send_http_response(connection, 200, "application/json",
                     serialize_queue_state());

  return true;
}

static void handle_connection(int connection) {
  int one = 1;

#ifdef SO_NOSIGPIPE
  setsockopt(connection, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof(one));
#endif

  setsockopt(connection, SOL_SOCKET, SO_KEEPALIVE, &one, sizeof(one));

  int receive_buffer = 4 << 20;

  setsockopt(connection, SOL_SOCKET, SO_RCVBUF, &receive_buffer,
             sizeof(receive_buffer));

  timeval timeout{};

  timeout.tv_sec = 30;
  setsockopt(connection, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout));
  timeout.tv_sec = 15;
  setsockopt(connection, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));

  std::string buffer;
  char chunk[8192];
  ssize_t count = recv(connection, chunk, sizeof(chunk), 0);

  if (count <= 0) {
    close(connection);
    return;
  }

  buffer.append(chunk, static_cast<size_t>(count));

  while (!starts_with_http_method(buffer) &&
         is_http_method_prefix(buffer)) {
    count = recv(connection, chunk, sizeof(chunk), 0);

    if (count <= 0) {
      close(connection);
      return;
    }

    buffer.append(chunk, static_cast<size_t>(count));
  }

  if (!starts_with_http_method(buffer)) {
    handle_pkg_handoff(connection, buffer);
    close(connection);
    return;
  }

  while (buffer.find("\r\n\r\n") == std::string::npos) {
    count = recv(connection, chunk, sizeof(chunk), 0);

    if (count <= 0) {
      close(connection);
      return;
    }

    buffer.append(chunk, static_cast<size_t>(count));

    if (buffer.size() > kMaxHeaderBytes)
      break;
  }

  const size_t header_end = buffer.find("\r\n\r\n");

  if (header_end == std::string::npos || header_end > kMaxHeaderBytes) {
    send_http_response(connection, 400, "text/plain", "bad request");
    close(connection);
    return;
  }

  const std::string headers = buffer.substr(0, header_end);
  const size_t first_space = headers.find(' ');
  const size_t second_space =
      first_space == std::string::npos
          ? std::string::npos
          : headers.find(' ', first_space + 1);

  if (first_space == std::string::npos ||
      second_space == std::string::npos) {
    send_http_response(connection, 400, "text/plain", "bad request");
    close(connection);
    return;
  }

  HttpRequest request;

  request.method = headers.substr(0, first_space);
  request.path =
      headers.substr(first_space + 1, second_space - first_space - 1);

  const size_t query_start = request.path.find('?');

  if (query_start != std::string::npos) {
    request.query = request.path.substr(query_start + 1);
    request.path.resize(query_start);
  }

  request.origin = request_header_value(headers, "origin");
  request.host = request_header_value(headers, "host");

  if (!parse_content_length(
          request_header_value(headers, "content-length"), request.length)) {
    send_http_response(connection, 400, "text/plain", "bad request");
    close(connection);
    return;
  }

  request.body = buffer.substr(header_end + 4);

  if (static_cast<uint64_t>(request.body.size()) > request.length)
    request.body.resize(static_cast<size_t>(request.length));

  if (serve_http_request(connection, request))
    close(connection);
}

static pthread_t install_worker_handle, listener_worker_handle;
static bool install_worker_started = false, listener_worker_started = false;

static void *listener_thread_main(void *) {
  while (!stopping) {
    const int listener_socket = listen_on(INADDR_ANY, kServerPort, 8);

    if (listener_socket < 0) {
      sleep(1);
      continue;
    }

    unsigned failures = 0;

    while (!stopping) {
      pollfd descriptor{listener_socket, POLLIN, 0};
      const int ready = poll(&descriptor, 1, 250);

      if (ready < 0 && errno != EINTR)
        break;

      if (ready <= 0)
        continue;

      if (!(descriptor.revents & POLLIN))
        break;

      const int connection = accept(listener_socket, nullptr, nullptr);

      if (connection >= 0) {
        failures = 0;
        handle_connection(connection);

        continue;
      }

      if (errno == EINTR || errno == ECONNABORTED)
        continue;

      if (++failures >= 3)
        break;

      usleep(100000);
    }

    close(listener_socket);

    if (!stopping)
      sleep(1);
  }

  return nullptr;
}

bool start_pkg_server() {
  if (!stopping)
    return true;

  mkdir(kPkgsDir, 0777);

  stopping = false;
  start_storage_scan();
  install_worker_started = pthread_create(&install_worker_handle, nullptr,
                                          install_worker_thread, nullptr) == 0;
  listener_worker_started =
      install_worker_started &&
      pthread_create(&listener_worker_handle, nullptr, listener_thread_main,
                     nullptr) == 0;

  if (!install_worker_started || !listener_worker_started) {
    stopping = true;

    if (listener_worker_started)
      pthread_join(listener_worker_handle, nullptr);

    if (install_worker_started)
      pthread_join(install_worker_handle, nullptr);

    listener_worker_started = install_worker_started = false;

    return false;
  }

  return true;
}

void stop_pkg_server() {
  stopping = true;

  if (listener_worker_started)
    pthread_join(listener_worker_handle, nullptr);

  if (install_worker_started)
    pthread_join(install_worker_handle, nullptr);

  for (int i = 0; i < 40 && active_upload_threads; ++i)
    usleep(50000);

  listener_worker_started = install_worker_started = false;
}

}
