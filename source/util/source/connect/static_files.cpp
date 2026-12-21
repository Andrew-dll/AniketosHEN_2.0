#include "connect/server_internal.hpp"

#include <atomic>
#include <cstdio>
#include <cstring>
#include <strings.h>

namespace web {
namespace {

constexpr uint64_t kFnvOffsetBasis = 14695981039346656037ULL;
constexpr uint64_t kFnvPrime = 1099511628211ULL;

std::atomic<unsigned> page_loads{0};

std::string_view extension(std::string_view name) {
  const size_t dot = name.rfind('.');
  return dot == std::string_view::npos ||
                 name.find('/', dot) != std::string_view::npos
             ? std::string_view{}
             : name.substr(dot);
}

bool ext_is(std::string_view ext, const char *want) {
  return ext.size() == std::strlen(want) &&
         strncasecmp(ext.data(), want, ext.size()) == 0;
}

std::string etag_of(const SiteFile &file) {
  uint64_t hash = kFnvOffsetBasis;
  for (uint64_t i = 0; i < *file.size; ++i)
    hash = (hash ^ file.data[i]) * kFnvPrime;
  char out[24];
  std::snprintf(out, sizeof(out), "\"%016llx\"",
                static_cast<unsigned long long>(hash));
  return out;
}

}

const SiteFile *site_find(const SiteFile *table, std::string_view decoded_path) {
  if (decoded_path.empty() || decoded_path.front() != '/')
    return nullptr;
  std::string_view name = decoded_path.substr(1);
  if (name.empty())
    name = "index.html";
  for (const SiteFile *file = table; file->name; ++file)
    if (name == file->name)
      return file;
  return nullptr;
}

const char *mime_of(std::string_view name) {
  static const struct {
    const char *suffix;
    const char *type;
  } kTypes[] = {{".html", "text/html; charset=utf-8"},
                {".css", "text/css; charset=utf-8"},
                {".js", "text/javascript; charset=utf-8"},
                {".mjs", "text/javascript; charset=utf-8"},
                {".json", "application/json"},
                {".webmanifest", "application/manifest+json"},
                {".png", "image/png"},
                {".webp", "image/webp"},
                {".svg", "image/svg+xml"},
                {".ico", "image/x-icon"},
                {".woff2", "font/woff2"},
                {".ttf", "font/ttf"},
                {".txt", "text/plain; charset=utf-8"}};
  const std::string_view ext = extension(name);
  for (const auto &type : kTypes)
    if (ext_is(ext, type.suffix))
      return type.type;
  return "application/octet-stream";
}

const char *cache_of(std::string_view name) {
  static constexpr const char *kLongLivedExtensions[] = {
      ".woff2", ".ttf", ".png", ".webp", ".svg", ".ico"};
  const std::string_view ext = extension(name);
  for (const char *candidate : kLongLivedExtensions)
    if (ext_is(ext, candidate))
      return "public, max-age=86400";
  return "no-cache";
}

bool serve_static(const Request &req, Response &res) {
  std::string decoded;
  if (!url_decode(req.path, decoded, false))
    return false;
  const SiteFile *file = site_find(kSiteFiles, decoded);
  if (!file)
    return false;
  if (std::string_view(file->name) == "index.html")
    ++page_loads;
  const std::string etag = etag_of(*file);
  res.content_type = mime_of(file->name);
  res.headers.emplace_back("Cache-Control", cache_of(file->name));
  res.headers.emplace_back("ETag", etag);
  const auto match = req.headers.find("if-none-match");
  if (match != req.headers.end() &&
      match->second.find(etag) != std::string::npos) {
    res.status = 304;
    res.content_type.clear();
    res.body.clear();
    return true;
  }
  res.status = 200;
  res.body.assign(reinterpret_cast<const char *>(file->data),
                  static_cast<size_t>(*file->size));
  return true;
}

unsigned site_page_loads() { return page_loads.load(); }
void site_reset_page_loads() { page_loads = 0; }

}
