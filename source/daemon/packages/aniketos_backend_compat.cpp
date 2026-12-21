/* Copyright (C) 2026 AniketosHEN
 *
 * Compatibility runtime for the nexHEN-derived backend modules
 * (Copyright (C) 2026 ItsJokerZz, GPL-3.0-or-later).
 */
#include "aniketos_backend/aniketos_backend_compat.hpp"

#include <aniketos/fs.h>

#include <ps5/klog.h>

#include <arpa/inet.h>
#include <cctype>
#include <cerrno>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <map>
#include <mutex>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

namespace aniketos::daemon::backend {
namespace {

std::mutex config_mutex;
bool config_loaded = false;
std::map<std::string, std::string> config_values;

void load_config_locked() {
  if (config_loaded)
    return;
  config_loaded = true;
  const std::string file_text = read_text_file(kPkgConfigPath);
  for (size_t start = 0; start < file_text.size();) {
    size_t end = file_text.find('\n', start);
    if (end == std::string::npos)
      end = file_text.size();
    const std::string line =
        ini_line(file_text.substr(start, end - start));
    start = end + 1;
    const size_t equals = line.find('=');
    if (equals == std::string::npos)
      continue;
    const std::string key = trim_text(line.substr(0, equals));
    if (!key.empty())
      config_values[key] = trim_text(line.substr(equals + 1));
  }
}

bool write_config_locked() {
  std::string text = "# AniketosHEN backend settings\n";
  for (const auto &entry : config_values)
    text += entry.first + "=" + entry.second + "\n";
  if (!mkdir_tree(kDataRoot))
    return false;
  return write_file_atomic(kPkgConfigPath, text.data(), text.size());
}

bool is_true_flag(const std::string &value) {
  return value == "true" || value == "1" || value == "on";
}

}

void hen_log(LogLevel level, const char *format, ...) {
  (void)level;
  char line[2048] = {};
  va_list args;
  va_start(args, format);
  const int written = vsnprintf(line, sizeof(line), format, args);
  va_end(args);
  if (written > 0)
    klog_printf("%s\n", line);
}

int notify(const char *format, ...) {
  char message[1024] = {};
  va_list args;
  va_start(args, format);
  const int written = vsnprintf(message, sizeof(message), format, args);
  va_end(args);
  if (written >= 0)
    aniketos_notify(true, "%s", message);
  return 0;
}

bool path_exists(const char *path) {
  struct stat info {};
  return path && stat(path, &info) == 0;
}

size_t fsize(const char *path) {
  struct stat info {};
  if (!path || stat(path, &info) != 0 || info.st_size < 0)
    return static_cast<size_t>(-1);
  return static_cast<size_t>(info.st_size);
}

std::string read_text_file(const std::string &path) {
  std::string contents;
  FILE *file = fopen(path.c_str(), "rb");
  if (!file)
    return contents;
  char buffer[4096];
  size_t count = 0;
  while ((count = fread(buffer, 1, sizeof(buffer), file)) > 0)
    contents.append(buffer, count);
  fclose(file);
  return contents;
}

bool write_asset(const char *path, const uint8_t *data, size_t size) {
  if (!path || !path[0] || (size != 0 && !data))
    return false;
  const std::string file_path(path);
  const size_t slash = file_path.find_last_of('/');
  if (slash != std::string::npos && slash > 0) {
    const std::string directory = file_path.substr(0, slash);
    if (!mkdir_tree(directory.c_str()))
      return false;
  }
  return write_file_atomic(path, data, size);
}

std::string trim_text(const std::string &text) {
  const size_t first = text.find_first_not_of(" \t\r\n");
  if (first == std::string::npos)
    return {};
  const size_t last = text.find_last_not_of(" \t\r\n");
  return text.substr(first, last - first + 1);
}

std::string base_name(const std::string &full_path) {
  const size_t separator = full_path.find_last_of("/\\");
  return separator == std::string::npos ? full_path
                                        : full_path.substr(separator + 1);
}

std::string ini_line(const std::string &line) {
  const size_t comment = line.find_first_of(";#");
  return trim_text(comment == std::string::npos ? line
                                                : line.substr(0, comment));
}

std::string upper_text(std::string text) {
  for (char &c : text)
    c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
  return text;
}

std::string lower_text(std::string text) {
  for (char &c : text)
    c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return text;
}

bool valid_title_id(const std::string &title_id) {
  if (title_id.size() != 9)
    return false;
  for (size_t i = 0; i < title_id.size(); ++i) {
    const unsigned char c = static_cast<unsigned char>(title_id[i]);
    const bool valid = i < 4 ? (c >= 'A' && c <= 'Z') : (c >= '0' && c <= '9');
    if (!valid)
      return false;
  }
  return true;
}

std::string sfo_text(const std::string &sfo, const char *wanted_key) {
  constexpr size_t kHeaderSize = 5 * sizeof(uint32_t);
  constexpr size_t kEntrySize = 16;
  if (!wanted_key || sfo.size() < kHeaderSize ||
      memcmp(sfo.data(), "\0PSF", 4) != 0)
    return {};

  uint32_t header[5];
  memcpy(header, sfo.data(), sizeof(header));
  const size_t key_table_offset = header[2];
  const size_t value_table_offset = header[3];
  const size_t entry_count = header[4];
  const size_t wanted_length = strlen(wanted_key);
  const size_t entry_capacity = (sfo.size() - kHeaderSize) / kEntrySize;

  for (size_t i = 0; i < entry_count && i < entry_capacity; ++i) {
    const size_t entry_offset = kHeaderSize + i * kEntrySize;
    uint16_t key_offset = 0;
    uint32_t value_length = 0;
    uint32_t value_offset = 0;
    memcpy(&key_offset, sfo.data() + entry_offset, sizeof(key_offset));
    memcpy(&value_length, sfo.data() + entry_offset + 4, sizeof(value_length));
    memcpy(&value_offset, sfo.data() + entry_offset + 12,
           sizeof(value_offset));

    if (key_table_offset >= sfo.size() ||
        key_offset >= sfo.size() - key_table_offset)
      continue;
    const size_t key_position = key_table_offset + key_offset;
    const size_t available_key = sfo.size() - key_position;
    const size_t key_length = strnlen(sfo.data() + key_position, available_key);
    if (key_length == available_key || key_length != wanted_length ||
        memcmp(sfo.data() + key_position, wanted_key, wanted_length) != 0)
      continue;

    if (value_table_offset > sfo.size() ||
        value_offset > sfo.size() - value_table_offset)
      continue;
    const size_t value_position = value_table_offset + value_offset;
    if (value_length > sfo.size() - value_position)
      continue;
    if (value_length == 0)
      return {};
    const char *value = sfo.data() + value_position;
    return std::string(value, strnlen(value, value_length));
  }
  return {};
}

bool list_dir(const std::string &path, std::vector<std::string> &names) {
  DIR *dir = opendir(path.c_str());
  if (!dir)
    return false;
  while (dirent *entry = readdir(dir)) {
    if (strcmp(entry->d_name, ".") != 0 && strcmp(entry->d_name, "..") != 0)
      names.push_back(entry->d_name);
  }
  closedir(dir);
  return true;
}

bool write_all(int fd, const void *buffer, size_t size) {
  const uint8_t *bytes = static_cast<const uint8_t *>(buffer);
  size_t written = 0;
  while (written < size) {
    const ssize_t count = write(fd, bytes + written, size - written);
    if (count < 0 && errno == EINTR)
      continue;
    if (count <= 0)
      return false;
    written += static_cast<size_t>(count);
  }
  return true;
}

size_t read_all(int fd, void *buffer, size_t size) {
  uint8_t *bytes = static_cast<uint8_t *>(buffer);
  size_t received = 0;
  while (received < size) {
    const ssize_t count = read(fd, bytes + received, size - received);
    if (count < 0 && errno == EINTR)
      continue;
    if (count <= 0)
      break;
    received += static_cast<size_t>(count);
  }
  return received;
}

bool send_all(int fd, const void *data, size_t size) {
  const uint8_t *bytes = static_cast<const uint8_t *>(data);
  size_t sent = 0;
  while (sent < size) {
    const ssize_t count =
        send(fd, bytes + sent, size - sent, MSG_NOSIGNAL);
    if (count < 0 && errno == EINTR)
      continue;
    if (count <= 0)
      return false;
    sent += static_cast<size_t>(count);
  }
  return true;
}

int listen_on(uint32_t host, int port, int backlog) {
  const int fd = socket(AF_INET, SOCK_STREAM, 0);
  if (fd < 0)
    return -1;
  const int enable = 1;
  (void)setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &enable, sizeof(enable));
  sockaddr_in address{};
  address.sin_family = AF_INET;
  address.sin_addr.s_addr = htonl(host);
  address.sin_port = htons(static_cast<uint16_t>(port));
  if (bind(fd, reinterpret_cast<sockaddr *>(&address), sizeof(address)) != 0 ||
      listen(fd, backlog) != 0) {
    const int saved_errno = errno;
    close(fd);
    errno = saved_errno;
    return -1;
  }
  return fd;
}

bool port_open(int port) {
  const int fd = socket(AF_INET, SOCK_STREAM, 0);
  if (fd < 0)
    return false;
  sockaddr_in address{};
  address.sin_family = AF_INET;
  address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  address.sin_port = htons(static_cast<uint16_t>(port));
  const bool connected =
      connect(fd, reinterpret_cast<sockaddr *>(&address), sizeof(address)) == 0;
  close(fd);
  return connected;
}

int64_t uptime_ms() {
  struct timespec now {};
  clock_gettime(CLOCK_MONOTONIC, &now);
  return static_cast<int64_t>(now.tv_sec) * 1000 + now.tv_nsec / 1000000;
}

bool config_enabled(const std::string &key) {
  std::lock_guard<std::mutex> lock(config_mutex);
  load_config_locked();
  const auto found = config_values.find(key);
  return found != config_values.end() && is_true_flag(found->second);
}

bool set_config_bool(const std::string &key, int override_flag, bool &saved) {
  std::lock_guard<std::mutex> lock(config_mutex);
  load_config_locked();
  const auto found = config_values.find(key);
  const bool exists = found != config_values.end();
  const bool current = exists && is_true_flag(found->second);
  const bool value = override_flag < 0 ? !current : override_flag != 0;
  const std::string previous = exists ? found->second : std::string();
  saved = value;
  config_values[key] = value ? "true" : "false";
  if (!write_config_locked()) {
    if (exists)
      config_values[key] = previous;
    else
      config_values.erase(key);
    return false;
  }
  return true;
}

bool toggle_config(const std::string &key, int override_flag) {
  bool saved = false;
  return set_config_bool(key, override_flag, saved) && saved;
}

std::string plugins_ini_template() {
  return "; Plugin rules (AniketosHEN title rules): [DEFAULT] or a title ID, then paths.\n"
         "; AniketosHEN plugin rules - edit with the Toolbox or by hand.\n"
         "; [DEFAULT]                   every title\n"
         "; [CUSA00001]                 one title; repeat the header for several\n"
         "; /path/plugin.prx            may be loaded by hand on those titles\n"
         "; /path/plugin.prx?autoload   loads by itself when one of them starts\n";
}

}
