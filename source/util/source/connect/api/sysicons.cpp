#include "api_common.hpp"
#include "connect/api.hpp"
#include "remote_sysicons.hpp"

#include <algorithm>
#include <cstdlib>
#include <dirent.h>
#include <fcntl.h>
#include <limits.h>
#include <mutex>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <utility>
#include <vector>

namespace web::api {
namespace {

namespace rs = remote_sysicons;

constexpr const char *kLongCacheControl = "private, max-age=86400";
constexpr size_t kMaxTableCount = 256;
constexpr size_t kMaxFonts = 256;

struct IconCache {
  std::mutex mutex;
  bool loaded = false;
  rs::Index index;
};

IconCache &icon_cache() {
  static IconCache cache;
  return cache;
}

bool read_exact_at(int fd, void *out, size_t size, off_t offset) {
  auto *cursor = static_cast<unsigned char *>(out);
  while (size > 0) {
    const ssize_t bytes = pread(fd, cursor, size, offset);
    if (bytes <= 0)
      return false;
    cursor += bytes;
    offset += bytes;
    size -= static_cast<size_t>(bytes);
  }
  return true;
}

void load_icon_set(uint32_t file, rs::Index *index) {
  const int fd = open(rs::kIconSets[file], O_RDONLY);
  if (fd < 0)
    return;
  struct stat st {};
  unsigned char head[rs::kHeaderSize];
  if (fstat(fd, &st) == 0 && read_exact_at(fd, head, sizeof(head), 0)) {
    const size_t tables_size = rs::tables_end(head, sizeof(head));
    if (tables_size && static_cast<uint64_t>(tables_size) <= static_cast<uint64_t>(st.st_size)) {
      std::vector<unsigned char> tables(tables_size);
      if (read_exact_at(fd, tables.data(), tables_size, 0))
        rs::add_icons(tables.data(), tables_size, static_cast<uint64_t>(st.st_size), file, index);
    }
  }
  close(fd);
}

void icon(Request &req, Response &res) {
  std::string name;
  if (!text_param(req, res, "name", &name, rs::kMaxName))
    return;
  if (!rs::valid_name(name)) {
    fail(res, 400, "invalid_name", "An icon name is letters, digits and _.");
    return;
  }
  rs::Span span{};
  bool found = false;
  {
    IconCache &cache = icon_cache();
    std::lock_guard<std::mutex> lock(cache.mutex);
    if (!cache.loaded) {
      for (uint32_t file = 0; file < rs::kIconSetCount; ++file)
        load_icon_set(file, &cache.index);
      cache.loaded = !cache.index.empty();
    }
    if (const rs::Span *entry = rs::resolve(cache.index, name)) {
      span = *entry;
      found = true;
    }
  }
  std::string body(found ? span.size : 0, '\0');
  const int fd = found ? open(rs::kIconSets[span.file], O_RDONLY) : -1;
  const bool read_ok =
      fd >= 0 && read_exact_at(fd, body.data(), body.size(), static_cast<off_t>(span.offset));
  if (fd >= 0)
    close(fd);
  const char *content_type =
      read_ok ? rs::image_type(reinterpret_cast<const unsigned char *>(body.data()), body.size())
              : nullptr;
  if (!content_type) {
    fail(res, 404, "not_found", "No such system icon on this firmware.");
    return;
  }
  res.status = 200;
  res.content_type = content_type;
  res.headers.emplace_back("Cache-Control", kLongCacheControl);
  res.headers.emplace_back("Content-Security-Policy",
                           "default-src 'none'; style-src 'unsafe-inline'; sandbox");
  res.body = std::move(body);
}

void font(Request &, Response &res) {
  const int fd = open(rs::kFontPath, O_RDONLY);
  struct stat st {};
  std::string body;
  if (fd >= 0 && fstat(fd, &st) == 0 && st.st_size > 0 &&
      static_cast<uint64_t>(st.st_size) <= rs::kMaxFont) {
    body.resize(static_cast<size_t>(st.st_size));
    if (!read_exact_at(fd, body.data(), body.size(), 0))
      body.clear();
  }
  if (fd >= 0)
    close(fd);
  if (!rs::is_font(reinterpret_cast<const unsigned char *>(body.data()), body.size())) {
    fail(res, 404, "not_found", "This firmware has no system icon font.");
    return;
  }
  res.status = 200;
  res.content_type = "font/ttf";
  res.headers.emplace_back("Cache-Control", kLongCacheControl);
  res.body = std::move(body);
}

enum class FontOpenStatus { NotFound, TooLarge, NotFont };

int open_system_font(const std::string &name, struct stat *st, const char **type,
                     FontOpenStatus *status) {
  *status = FontOpenStatus::NotFound;
  for (const char *folder : rs::kFontFolders) {
    const std::string path = std::string(folder) + "/" + name;
    const int fd = open(path.c_str(), O_RDONLY | O_NOFOLLOW);
    if (fd < 0)
      continue;
    char real_path[PATH_MAX];
    unsigned char head[12];
    const std::string folder_prefix = std::string(folder) + "/";
    if (!realpath(path.c_str(), real_path) ||
        std::string(real_path).rfind(folder_prefix, 0) != 0 || fstat(fd, st) != 0 ||
        !S_ISREG(st->st_mode)) {
      close(fd);
      continue;
    }
    if (static_cast<uint64_t>(st->st_size) > rs::kMaxSystemFont) {
      close(fd);
      *status = FontOpenStatus::TooLarge;
      return -1;
    }
    *type = read_exact_at(fd, head, sizeof(head), 0) ? rs::font_type(head, sizeof(head)) : nullptr;
    if (!*type) {
      close(fd);
      *status = FontOpenStatus::NotFont;
      return -1;
    }
    return fd;
  }
  return -1;
}

bool font_has(int fd, uint64_t file_size, const std::vector<uint32_t> &code_points) {
  unsigned char head[12];
  if (!read_exact_at(fd, head, sizeof(head), 0))
    return false;
  const size_t dir_size = rs::table_dir_size(head, sizeof(head));
  if (!dir_size || dir_size > file_size || dir_size > 12 + 16 * kMaxTableCount)
    return false;
  std::vector<unsigned char> dir(dir_size);
  uint32_t cmap_offset = 0;
  uint32_t cmap_length = 0;
  if (!read_exact_at(fd, dir.data(), dir.size(), 0) ||
      !rs::find_table(dir.data(), dir.size(), "cmap", &cmap_offset, &cmap_length) ||
      !cmap_length || cmap_length > rs::kMaxCmap ||
      uint64_t(cmap_offset) + cmap_length > file_size)
    return false;
  std::vector<unsigned char> cmap(cmap_length);
  if (!read_exact_at(fd, cmap.data(), cmap.size(), cmap_offset))
    return false;
  for (const uint32_t code_point : code_points)
    if (!rs::cmap_has(cmap.data(), cmap.size(), code_point))
      return false;
  return true;
}

void fonts(Request &req, Response &res) {
  std::vector<uint32_t> code_points;
  const auto filter = req.query.find("has");
  if (filter != req.query.end() && !rs::parse_has(filter->second, &code_points)) {
    fail(res, 400, "invalid_has", "has= takes up to 16 code points in hex, comma separated.");
    return;
  }
  cJSON *data = cJSON_CreateObject();
  cJSON *list = cJSON_AddArrayToObject(data, "fonts");
  std::vector<std::string> seen;
  for (const char *folder : rs::kFontFolders) {
    DIR *dir = opendir(folder);
    if (!dir)
      continue;
    std::vector<std::string> names;
    while (const dirent *entry = readdir(dir)) {
      if (rs::valid_font_name(entry->d_name))
        names.emplace_back(entry->d_name);
    }
    closedir(dir);
    std::sort(names.begin(), names.end());
    for (const std::string &name : names) {
      if (std::find(seen.begin(), seen.end(), name) != seen.end() || seen.size() >= kMaxFonts)
        continue;
      struct stat st {};
      const char *type = nullptr;
      FontOpenStatus status = FontOpenStatus::NotFound;
      const int fd = open_system_font(name, &st, &type, &status);
      if (fd < 0)
        continue;
      const bool selected =
          code_points.empty() || font_has(fd, static_cast<uint64_t>(st.st_size), code_points);
      close(fd);
      seen.push_back(name);
      if (!selected)
        continue;
      cJSON *entry = cJSON_CreateObject();
      cJSON_AddStringToObject(entry, "name", name.c_str());
      cJSON_AddNumberToObject(entry, "size", static_cast<double>(st.st_size));
      cJSON_AddStringToObject(entry, "type", type);
      cJSON_AddItemToArray(list, entry);
    }
  }
  res.headers.emplace_back("Cache-Control", "private, max-age=300");
  ok(res, data);
}

void system_font(Request &req, Response &res) {
  std::string name;
  if (!text_param(req, res, "name", &name, rs::kMaxName))
    return;
  if (!rs::valid_font_name(name)) {
    fail(res, 400, "invalid_name",
         "A font name is letters, digits, . _ - and ends in .otf or .ttf.");
    return;
  }
  struct stat st {};
  const char *type = nullptr;
  FontOpenStatus status = FontOpenStatus::NotFound;
  const int fd = open_system_font(name, &st, &type, &status);
  if (fd < 0) {
    switch (status) {
    case FontOpenStatus::TooLarge:
      fail(res, 413, "too_large", "This font is larger than 32 MiB.");
      break;
    case FontOpenStatus::NotFont:
      fail(res, 415, "bad_type", "This file is not a font.");
      break;
    case FontOpenStatus::NotFound:
      fail(res, 404, "not_found", "No such system font on this console.");
      break;
    }
    return;
  }
  res.status = 200;
  res.content_type = type;
  res.headers.emplace_back("Cache-Control", kLongCacheControl);
  res.headers.emplace_back("X-Content-Type-Options", "nosniff");
  res.file_fd = fd;
  res.file_length = st.st_size;
}

}

void register_sysicons() {
  route(Method::Get, "/api/v1/system/font", Authed, font);
  route(Method::Get, "/api/v1/system/icons/{name}", Authed, icon);
  route(Method::Get, "/api/v1/system/fonts", Authed, fonts);
  route(Method::Get, "/api/v1/system/fonts/{name}", Authed, system_font);
}

}
