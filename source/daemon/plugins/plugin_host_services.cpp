#include "plugin_host_services.hpp"
#include <aniketos/notify.h>
#include <aniketos/plugin_manager.hpp>

#include <algorithm>
#include <cerrno>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <utility>

namespace aniketos::daemon::plugin_host {
namespace {

constexpr size_t kMaxConfigFile = 64u * 1024u;

bool valid_owner(std::string_view owner) {
  if (owner.empty() || owner.size() >= 64) return false;
  return std::all_of(owner.begin(), owner.end(), [](unsigned char c) {
    return c >= 0x21 && c <= 0x7e && c != '/' && c != '\\';
  });
}

bool valid_key(std::string_view key) {
  if (key.empty() || key.size() >= 64) return false;
  return std::all_of(key.begin(), key.end(), [](unsigned char c) {
    return c >= 0x21 && c <= 0x7e && c != '=';
  });
}

bool valid_value(std::string_view value) {
  if (value.size() >= 4096) return false;
  return value.find('\n') == std::string_view::npos &&
         value.find('\r') == std::string_view::npos;
}

void ensure_directory(const std::string &path) {
  const size_t slash = path.find_last_of('/');
  if (slash != std::string::npos && slash != 0)
    (void)mkdir(path.substr(0, slash).c_str(), 0777);
  (void)mkdir(path.c_str(), 0777);
}

bool read_file(const std::string &path, std::string &out) {
  out.clear();
  int fd = -1;
  do {
    fd = open(path.c_str(), O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
  } while (fd < 0 && errno == EINTR);
  if (fd < 0) return false;
  char buffer[4096];
  for (;;) {
    const ssize_t count = read(fd, buffer, sizeof(buffer));
    if (count > 0) {
      if (static_cast<size_t>(count) > kMaxConfigFile - out.size()) {
        close(fd);
        out.clear();
        return false;
      }
      out.append(buffer, static_cast<size_t>(count));
      continue;
    }
    if (count == 0) {
      close(fd);
      return true;
    }
    if (errno == EINTR) continue;
    close(fd);
    out.clear();
    return false;
  }
}

bool write_file(const std::string &path, const std::string &body) {
  int fd = -1;
  do {
    fd = open(path.c_str(),
              O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW | O_CLOEXEC, 0666);
  } while (fd < 0 && errno == EINTR);
  if (fd < 0) return false;
  size_t offset = 0;
  while (offset < body.size()) {
    const ssize_t written =
        write(fd, body.data() + offset, body.size() - offset);
    if (written < 0) {
      if (errno == EINTR) continue;
      close(fd);
      (void)unlink(path.c_str());
      return false;
    }
    if (written == 0) {
      close(fd);
      (void)unlink(path.c_str());
      return false;
    }
    offset += static_cast<size_t>(written);
  }
  if (close(fd) != 0) {
    (void)unlink(path.c_str());
    return false;
  }
  return true;
}

}

ConfigStore::ConfigStore(std::string root) : root_(std::move(root)) {}

std::string ConfigStore::path_for(std::string_view owner) const {
  return root_ + "/" + std::string(owner) + ".cfg";
}

void ConfigStore::load(std::string_view owner) {
  std::map<std::string, std::string> values;
  std::string body;
  if (read_file(path_for(owner), body)) {
    size_t line_start = 0;
    while (line_start < body.size()) {
      const size_t line_end = body.find('\n', line_start);
      const size_t line_length =
          (line_end == std::string::npos ? body.size() : line_end) -
          line_start;
      const std::string_view line(body.data() + line_start, line_length);
      const size_t separator = line.find('=');
      if (separator != std::string_view::npos && separator > 0) {
        values.emplace(std::string(line.substr(0, separator)),
                       std::string(line.substr(separator + 1)));
      }
      if (line_end == std::string::npos) break;
      line_start = line_end + 1;
    }
  }
  cache_[std::string(owner)] = std::move(values);
}

bool ConfigStore::save(std::string_view owner) {
  const auto found = cache_.find(std::string(owner));
  if (found == cache_.end()) return false;
  std::string body;
  size_t total = 0;
  for (const auto &[key, value] : found->second) {
    const size_t line_size = key.size() + value.size() + 2;
    if (line_size > kMaxConfigFile - total) return false;
    total += line_size;
    body += key;
    body += '=';
    body += value;
    body += '\n';
  }
  ensure_directory(root_);
  return write_file(path_for(owner), body);
}

plugin_ui::Status ConfigStore::get(std::string_view owner,
                                   std::string_view key,
                                   std::vector<uint8_t> &value) {
  value.clear();
  if (!valid_owner(owner)) return plugin_ui::Status::InvalidArgument;
  std::lock_guard<std::mutex> lock(mutex_);
  const std::string owner_key(owner);
  if (!cache_.contains(owner_key)) load(owner);
  const auto &values = cache_.at(owner_key);
  const auto found = values.find(std::string(key));
  if (found == values.end()) return plugin_ui::Status::NotFound;
  value.assign(found->second.begin(), found->second.end());
  return plugin_ui::Status::Ok;
}

plugin_ui::Status ConfigStore::set(std::string_view owner,
                                   std::string_view key,
                                   std::string_view value) {
  if (!valid_owner(owner) || !valid_key(key) || !valid_value(value))
    return plugin_ui::Status::InvalidArgument;
  std::lock_guard<std::mutex> lock(mutex_);
  const std::string owner_key(owner);
  if (!cache_.contains(owner_key)) load(owner);
  auto &values = cache_[owner_key];
  const std::string key_string(key);
  const std::string new_value(value);
  size_t total = 0;
  bool replacing = false;
  for (const auto &[entry_key, entry_value] : values) {
    const size_t value_size =
        entry_key == key_string ? new_value.size() : entry_value.size();
    const size_t line_size = entry_key.size() + value_size + 2;
    if (line_size > kMaxConfigFile - total)
      return plugin_ui::Status::InvalidArgument;
    total += line_size;
    if (entry_key == key_string) replacing = true;
  }
  if (!replacing) {
    const size_t line_size = key_string.size() + new_value.size() + 2;
    if (line_size > kMaxConfigFile - total)
      return plugin_ui::Status::InvalidArgument;
  }
  const auto existing = values.find(key_string);
  const bool had_old = existing != values.end();
  std::string old_value;
  if (had_old) old_value = existing->second;
  if (had_old)
    existing->second = new_value;
  else
    values.emplace(key_string, new_value);
  if (!save(owner_key)) {
    if (had_old)
      existing->second = std::move(old_value);
    else
      values.erase(key_string);
    return plugin_ui::Status::InvalidState;
  }
  return plugin_ui::Status::Ok;
}

PluginHostServices::PluginHostServices(ConfigStore &store) : store_(store) {}

plugin_ui::Status PluginHostServices::log(std::string_view, uint32_t,
                                          std::string_view) {
  return plugin_ui::Status::Ok;
}

plugin_ui::Status PluginHostServices::notify(std::string_view,
                                             std::string_view message) {
  aniketos_notify(false, "%.*s", static_cast<int>(message.size()),
                  message.empty() ? "" : message.data());
  return plugin_ui::Status::Ok;
}

plugin_ui::Status PluginHostServices::config_get(std::string_view owner,
                                                 std::string_view key,
                                                 std::vector<uint8_t> &value) {
  return store_.get(owner, key, value);
}

plugin_ui::Status PluginHostServices::config_set(std::string_view owner,
                                                 std::string_view key,
                                                 std::string_view value) {
  return store_.set(owner, key, value);
}

PluginHostServices &host_services() {
  static ConfigStore store(plugin::kInstallRoot + std::string("/config"));
  static PluginHostServices services(store);
  return services;
}

}
