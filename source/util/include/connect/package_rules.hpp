#pragma once

#include "connect/payload_rules.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace web::package_rules {

constexpr uint64_t kFreeSpaceMargin = 1024ull * 1024ull * 1024ull;
constexpr size_t kMaxNameLength = 200;

constexpr uint64_t fnv1a64(std::string_view text) {
  uint64_t h = 1469598103934665603ull;
  for (const char c : text) {
    h ^= static_cast<uint8_t>(c);
    h *= 1099511628211ull;
  }
  return h;
}

constexpr uint32_t fnv1a32(std::string_view text) {
  uint32_t h = 2166136261u;
  for (const char c : text) {
    h ^= static_cast<uint8_t>(c);
    h *= 16777619u;
  }
  return h;
}

inline std::string file_id(std::string_view path) {
  static constexpr char kHexDigits[] = "0123456789abcdef";
  const uint64_t h = fnv1a64(path);
  std::string id(16, '0');
  for (size_t i = 0; i < 16; ++i) {
    const unsigned shift = 60u - static_cast<unsigned>(i) * 4u;
    id[i] = kHexDigits[(h >> shift) & 0xF];
  }
  return id;
}

inline bool valid_file_id(std::string_view id) {
  if (id.size() != 16)
    return false;
  for (const char c : id)
    if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f')))
      return false;
  return true;
}

inline bool ends_with_nocase(std::string_view text, std::string_view tail) {
  if (text.size() < tail.size())
    return false;
  text.remove_prefix(text.size() - tail.size());
  const auto lower = [](char c) {
    return static_cast<char>(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c);
  };
  for (size_t i = 0; i < tail.size(); ++i)
    if (lower(text[i]) != lower(tail[i]))
      return false;
  return true;
}

inline const char *image_type(std::string_view name) {
  if (ends_with_nocase(name, ".ffpkg"))
    return "ufs";
  if (ends_with_nocase(name, ".exfat"))
    return "exfat";
  if (ends_with_nocase(name, ".ffpfs"))
    return "pfs";
  return "";
}

inline std::string safe_name(std::string name) {
  if (name.empty() || name.size() > kMaxNameLength || name[0] == '.')
    return {};
  for (const char c : name)
    if (static_cast<unsigned char>(c) < 0x20 || c == 0x7F || c == '/' ||
        c == '\\' || c == ':')
      return {};
  return name;
}

inline std::string package_name(std::string_view raw) {
  std::string name = safe_name(payload_rules::decoded_file_name(raw));
  return name.size() > 4 && ends_with_nocase(name, ".pkg") ? name : std::string();
}

inline std::string image_name(std::string_view raw) {
  std::string name = safe_name(payload_rules::decoded_file_name(raw));
  return *image_type(name) ? name : std::string();
}

inline bool url_allowed(std::string_view url) {
  if (url.size() > 2048)
    return false;
  size_t host = 0;
  if (url.compare(0, 8, "https://") == 0)
    host = 8;
  else if (url.compare(0, 7, "http://") == 0)
    host = 7;
  else
    return false;
  if (host >= url.size() || url[host] == '/' || url[host] == ':' || url[host] == '@' ||
      url[host] == '?' || url[host] == '#')
    return false;
  for (const char c : url)
    if (static_cast<unsigned char>(c) <= 0x20 || c == 0x7F)
      return false;
  return true;
}

inline std::string url_package_name(std::string_view url) {
  std::string_view path = url.substr(0, url.find_first_of("?#"));
  const size_t scheme = path.find("://");
  if (scheme != std::string_view::npos)
    path.remove_prefix(scheme + 3);
  const size_t slash = path.find_last_of('/');
  const std::string name =
      slash == std::string_view::npos ? std::string() : package_name(path.substr(slash + 1));
  return name.empty() ? "download-" + file_id(url).substr(0, 8) + ".pkg" : name;
}

inline std::string shellui_path(const std::string &path) {
  if (path.compare(0, 6, "/data/") == 0)
    return "/user" + path;
  if (path.size() > 10 && path.compare(0, 8, "/mnt/usb") == 0 && path[8] >= '0' &&
      path[8] <= '7' && path[9] == '/')
    return path.substr(4);
  return path;
}

inline std::string location(std::string_view path) {
  if (path.compare(0, 8, "/mnt/usb") == 0 && path.size() > 8 && path[8] >= '0' &&
      path[8] <= '7' && (path.size() == 9 || path[9] == '/'))
    return "usb" + std::string(1, path[8]);
  if (path.compare(0, 8, "/mnt/ext") == 0 && path.size() > 8 &&
      (path[8] == '0' || path[8] == '1') && (path.size() == 9 || path[9] == '/'))
    return "ext" + std::string(1, path[8]);
  return "internal";
}

struct SmpConfig {
  std::vector<std::string> roots;
  unsigned depth = 1;
};

inline std::vector<std::string> smp_default_roots() {
  std::vector<std::string> roots = {"/data/homebrew", "/data/etaHEN/games"};
  for (const char *base : {"/mnt/ext0", "/mnt/ext1"}) {
    roots.push_back(std::string(base) + "/homebrew");
    roots.push_back(std::string(base) + "/etaHEN/games");
  }
  for (int i = 0; i < 8; ++i)
    roots.push_back("/mnt/usb" + std::to_string(i) + "/homebrew");
  for (int i = 0; i < 8; ++i)
    roots.push_back("/mnt/usb" + std::to_string(i) + "/etaHEN/games");
  for (int i = 0; i < 8; ++i)
    roots.push_back("/mnt/usb" + std::to_string(i));
  roots.push_back("/mnt/ext0");
  roots.push_back("/mnt/ext1");
  return roots;
}

inline std::string trim(std::string_view text) {
  constexpr std::string_view kWhitespace = " \t\r\n";
  const size_t start = text.find_first_not_of(kWhitespace);
  if (start == std::string_view::npos)
    return {};
  const size_t end = text.find_last_not_of(kWhitespace);
  return std::string(text.substr(start, end - start + 1));
}

inline SmpConfig smp_config(std::string_view text) {
  SmpConfig cfg;
  bool recursive = false;
  while (!text.empty()) {
    const size_t nl = text.find('\n');
    const std::string line = trim(text.substr(0, nl));
    text = nl == std::string_view::npos ? std::string_view() : text.substr(nl + 1);
    const size_t eq = line.find('=');
    if (line.empty() || line[0] == '#' || line[0] == ';' || eq == std::string::npos)
      continue;
    const std::string key = trim(std::string_view(line).substr(0, eq));
    std::string value = trim(std::string_view(line).substr(eq + 1));
    if (key == "scanpath") {
      while (value.size() > 1 && value.back() == '/')
        value.pop_back();
      if (value.size() > 1 && value[0] == '/' && value.find("/..") == std::string::npos)
        cfg.roots.push_back(std::move(value));
    } else if (key == "scan_depth") {
      if (value == "1" || value == "2")
        cfg.depth = static_cast<unsigned>(value[0] - '0');
    } else if (key == "recursive_scan") {
      recursive = value == "1";
    }
  }
  if (recursive)
    cfg.depth = 2;
  if (cfg.roots.empty())
    cfg.roots = smp_default_roots();
  return cfg;
}

inline std::string smp_mount_point(const std::string &path) {
  static constexpr char kHexDigits[] = "0123456789abcdef";
  constexpr size_t kMaxMountLength = 1023;
  constexpr size_t kHashSuffixLength = 9;
  const size_t slash = path.find_last_of('/');
  const std::string file = slash == std::string::npos ? path : path.substr(slash + 1);
  const size_t dot = file.find_last_of('.');
  std::string name = dot == std::string::npos ? file : file.substr(0, dot);
  const size_t max_name = kMaxMountLength - kHashSuffixLength;
  if (name.size() > max_name)
    name.resize(max_name);
  const uint32_t h = fnv1a32(path);
  name += '_';
  for (int i = 0; i < 8; ++i)
    name += kHexDigits[(h >> (28 - 4 * i)) & 0xF];
  return "/mnt/shadowmnt/" + name;
}

inline std::string smp_upload_root(const SmpConfig &cfg) {
  for (const std::string &root : cfg.roots)
    if (root.compare(0, 6, "/data/") == 0)
      return root;
  return "/data/homebrew";
}

}
