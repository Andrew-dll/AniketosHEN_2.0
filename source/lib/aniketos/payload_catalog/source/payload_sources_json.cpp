#include <aniketos/payload_sources_json.hpp>

#include <cJSON.hpp>

#include <algorithm>
#include <cerrno>
#include <cctype>
#include <cstddef>
#include <fcntl.h>
#include <string>
#include <string_view>
#include <sys/stat.h>
#include <unistd.h>
#include <unordered_set>
#include <utility>

namespace aniketos::payload_catalog {
namespace {

bool write_all(int fd, std::string_view data) {
  std::size_t offset = 0;
  while (offset < data.size()) {
    const ssize_t written =
        write(fd, data.data() + offset, data.size() - offset);
    if (written < 0) {
      if (errno == EINTR)
        continue;
      return false;
    }
    if (written == 0)
      return false;
    offset += static_cast<std::size_t>(written);
  }
  return true;
}

bool read_all(int fd, std::string &data) {
  std::size_t offset = 0;
  while (offset < data.size()) {
    const ssize_t count = read(fd, data.data() + offset, data.size() - offset);
    if (count < 0) {
      if (errno == EINTR)
        continue;
      return false;
    }
    if (count == 0)
      return false;
    offset += static_cast<std::size_t>(count);
  }
  return true;
}

bool sync_fd(int fd) {
  while (fsync(fd) != 0) {
    if (errno != EINTR)
      return false;
  }
  return true;
}

bool atomic_write(const char *path, std::string_view body) {
  if (!path || !path[0])
    return false;
  const std::string target(path);
  const std::size_t slash = target.find_last_of('/');
  if (slash != std::string::npos) {
    const std::string parent = target.substr(0, slash);
    if (!parent.empty() && mkdir(parent.c_str(), 0755) != 0 &&
        errno != EEXIST)
      return false;
  }

  std::string temp_path = target + ".tmp.XXXXXX";
  const int fd = mkstemp(temp_path.data());
  if (fd < 0)
    return false;
  const bool written = write_all(fd, body) && sync_fd(fd);
  close(fd);
  if (!written) {
    unlink(temp_path.c_str());
    return false;
  }
  if (chmod(temp_path.c_str(), 0644) != 0 ||
      rename(temp_path.c_str(), path) != 0) {
    unlink(temp_path.c_str());
    return false;
  }

  if (slash != std::string::npos) {
    const std::string parent = target.substr(0, slash + 1);
    const int dir_fd = open(parent.c_str(), O_RDONLY | O_DIRECTORY);
    if (dir_fd >= 0) {
      fsync(dir_fd);
      close(dir_fd);
    }
  }
  return true;
}

}

SourcesFile default_sources() {
  SourcesFile out;
  out.sources.push_back({std::string(kBuiltinSourceName),
                         std::string(kBuiltinSourceUrl), true});
  return out;
}

bool parse_sources(std::string_view json, SourcesFile *out) {
  if (!out || json.empty() || json.size() > kMaxCatalogBytes ||
      json.find('\0') != std::string_view::npos)
    return false;
  const std::string text(json);
  const char *end = nullptr;
  cJSON *root = cJSON_ParseWithOpts(text.c_str(), &end, 0);
  if (root) {
    while (end && *end && std::isspace(static_cast<unsigned char>(*end)))
      ++end;
    if (end && *end) {
      cJSON_Delete(root);
      return false;
    }
  }
  if (!root)
    return false;
  const cJSON *items = root;
  if (cJSON_IsObject(root))
    items = cJSON_GetObjectItemCaseSensitive(root, "sources");
  if (!cJSON_IsArray(items)) {
    cJSON_Delete(root);
    return false;
  }

  SourcesFile parsed;
  parsed.sources.push_back(default_sources().sources.front());
  std::unordered_set<std::string> seen_urls;
  std::size_t user_count = 0;
  const cJSON *entry = nullptr;
  cJSON_ArrayForEach(entry, items) {
    if (!cJSON_IsObject(entry))
      continue;
    const cJSON *url = cJSON_GetObjectItemCaseSensitive(entry, "url");
    if (!cJSON_IsString(url) || !url->valuestring)
      continue;
    const std::string source_url = trim(url->valuestring);
    if (!is_https_url(source_url) || !valid_url(source_url))
      continue;
    const cJSON *builtin = cJSON_GetObjectItemCaseSensitive(entry, "builtin");
    if (cJSON_IsTrue(builtin))
      continue;
    if (source_url == parsed.sources.front().url)
      continue;
    if (!seen_urls.insert(source_url).second)
      continue;
    if (user_count >= kMaxSources)
      break;
    const cJSON *name = cJSON_GetObjectItemCaseSensitive(entry, "name");
    std::string source_name =
        cJSON_IsString(name) && name->valuestring ? trim(name->valuestring)
                                                  : std::string{};
    if (source_name.empty())
      source_name = source_url;
    source_name = truncate_utf8(source_name, kMaxNameLength);
    parsed.sources.push_back({std::move(source_name), source_url, false});
    ++user_count;
  }
  cJSON_Delete(root);
  *out = std::move(parsed);
  return true;
}

std::string serialize_sources(const SourcesFile &sources) {
  cJSON *root = cJSON_CreateObject();
  if (!root)
    return {};
  cJSON_AddNumberToObject(root, "version", 1);
  cJSON *array = cJSON_AddArrayToObject(root, "sources");
  if (!array) {
    cJSON_Delete(root);
    return {};
  }

  auto append_source = [array](const std::string &name, const std::string &url,
                               bool builtin) {
    cJSON *entry = cJSON_CreateObject();
    if (!entry)
      return false;
    cJSON_AddStringToObject(entry, "name", name.c_str());
    cJSON_AddStringToObject(entry, "url", url.c_str());
    cJSON_AddBoolToObject(entry, "builtin", builtin);
    cJSON_AddItemToArray(array, entry);
    return true;
  };

  bool builtin_written = false;
  for (const Source &source : sources.sources) {
    if (source.builtin && builtin_written)
      continue;
    if (append_source(source.name, source.url, source.builtin))
      builtin_written = builtin_written || source.builtin;
  }
  if (!builtin_written)
    append_source(std::string(kBuiltinSourceName),
                  std::string(kBuiltinSourceUrl), true);

  char *text = cJSON_PrintUnformatted(root);
  cJSON_Delete(root);
  if (!text)
    return {};
  std::string out(text);
  cJSON_free(text);
  out.push_back('\n');
  return out;
}

bool load_sources_file(const char *path, SourcesFile *out) {
  if (!out)
    return false;
  *out = default_sources();
  if (!path)
    return false;
  const int fd = open(path, O_RDONLY);
  if (fd < 0)
    return false;
  struct stat st {};
  if (fstat(fd, &st) != 0 || st.st_size <= 0 ||
      static_cast<std::size_t>(st.st_size) > kMaxCatalogBytes) {
    close(fd);
    return false;
  }
  std::string body(static_cast<std::size_t>(st.st_size), '\0');
  const bool read_succeeded = read_all(fd, body);
  close(fd);
  if (!read_succeeded)
    return false;
  SourcesFile parsed;
  if (!parse_sources(body, &parsed))
    return false;
  *out = std::move(parsed);
  return true;
}

bool save_sources_file(const char *path, const SourcesFile &sources) {
  const std::string body = serialize_sources(sources);
  if (body.empty())
    return false;
  return atomic_write(path, body);
}

bool add_source(SourcesFile *sources, std::string_view name,
                std::string_view url, std::string *error) {
  auto fail = [error](const char *reason) {
    if (error)
      *error = reason;
    return false;
  };
  if (!sources)
    return fail("invalid");
  const std::string clean_url = trim(url);
  if (!is_https_url(clean_url) || !valid_url(clean_url))
    return fail("url");
  if (sources->sources.size() >= kMaxSources + 1)
    return fail("limit");
  for (const Source &source : sources->sources) {
    if (source.url == clean_url)
      return fail("duplicate");
  }
  std::string clean_name = trim(name);
  if (clean_name.empty())
    clean_name = clean_url;
  clean_name = truncate_utf8(clean_name, kMaxNameLength);
  sources->sources.push_back({std::move(clean_name), clean_url, false});
  return true;
}

bool remove_source(SourcesFile *sources, std::string_view url) {
  if (!sources)
    return false;
  const auto it = std::find_if(sources->sources.begin(), sources->sources.end(),
                               [url](const Source &source) {
                                 return !source.builtin && source.url == url;
                               });
  if (it == sources->sources.end())
    return false;
  sources->sources.erase(it);
  return true;
}

}
