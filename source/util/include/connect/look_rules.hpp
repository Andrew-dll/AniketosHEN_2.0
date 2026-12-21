#pragma once

#include "connect/media_rules.hpp"

#include <aniketos/distribution.h>

#include <cstddef>
#include <string>
#include <string_view>

namespace web::look_rules {

enum class Use { Background, Particle, Avatar };

inline bool starts_with(std::string_view text, std::string_view prefix) {
  return text.size() >= prefix.size() && text.substr(0, prefix.size()) == prefix;
}

inline std::string util_path(std::string_view shellui_path) {
  constexpr std::string_view kUserPrefix = "/user/";
  if (starts_with(shellui_path, kUserPrefix))
    shellui_path.remove_prefix(kUserPrefix.size() - 1);
  return std::string(shellui_path);
}

inline std::string_view file_in(std::string_view path, std::string_view folder) {
  if (!starts_with(path, folder) || path.size() <= folder.size() + 1 ||
      path[folder.size()] != '/')
    return {};
  const std::string_view name = path.substr(folder.size() + 1);
  if (name.front() == '.' || name.find('/') != std::string_view::npos)
    return {};
  for (const char c : name)
    if (static_cast<unsigned char>(c) < 0x20 || c == 0x7F)
      return {};
  return name;
}

inline bool kind_file(std::string_view path, const char *kind_name) {
  if (!kind_name)
    return false;
  const media_rules::Kind *kind = media_rules::find_kind(kind_name);
  if (!kind)
    return false;
  const std::string_view name = file_in(path, kind->folder);
  return !name.empty() && media_rules::takes(*kind, media_rules::extension(name));
}

inline bool profile_picture(std::string_view path) {
  constexpr std::string_view kCachePrefix = "/system_data/priv/cache/profile/0x";
  constexpr std::string_view kAvatarSuffix = "/avatar.png";
  constexpr size_t kProfileIdLength = 8;
  if (!starts_with(path, kCachePrefix) ||
      path.size() != kCachePrefix.size() + kProfileIdLength + kAvatarSuffix.size() ||
      path.substr(kCachePrefix.size() + kProfileIdLength) != kAvatarSuffix)
    return false;
  const std::string_view id = path.substr(kCachePrefix.size(), kProfileIdLength);
  for (const char c : id)
    if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F')))
      return false;
  return true;
}

inline bool allowed(std::string_view path, Use use) {
  switch (use) {
  case Use::Background: {
    if (kind_file(path, "video") || kind_file(path, "picture"))
      return true;
    constexpr std::string_view kUsbPrefix = "/mnt/usb";
    constexpr std::string_view kVideoSuffix = "/" ANIKETOS_DIST_DIR_NAME "/videos";
    if (!starts_with(path, kUsbPrefix) || path.size() <= kUsbPrefix.size() ||
        path[kUsbPrefix.size()] < '0' || path[kUsbPrefix.size()] > '7')
      return false;
    const std::string_view folder =
        path.substr(0, kUsbPrefix.size() + 1 + kVideoSuffix.size());
    if (folder.substr(kUsbPrefix.size() + 1) != kVideoSuffix)
      return false;
    const std::string_view name = file_in(path, folder);
    const media_rules::Kind *video_kind = media_rules::find_kind("video");
    return !name.empty() && video_kind &&
           media_rules::takes(*video_kind, media_rules::extension(name));
  }
  case Use::Particle: {
    const std::string_view builtin =
        file_in(path, ANIKETOS_DIST_DATA_ROOT "/ShellUI/particles/builtin");
    return kind_file(path, "particle") ||
           (!builtin.empty() && media_rules::extension(builtin) == ".png");
  }
  case Use::Avatar:
    return kind_file(path, "avatar") || profile_picture(path);
  }
  return false;
}

inline std::string url_segment(std::string_view name) {
  constexpr char kHexDigits[] = "0123456789ABCDEF";
  std::string encoded;
  encoded.reserve(name.size());
  for (const char c : name) {
    const unsigned char byte = static_cast<unsigned char>(c);
    if ((byte >= 'A' && byte <= 'Z') || (byte >= 'a' && byte <= 'z') ||
        (byte >= '0' && byte <= '9') || byte == '-' || byte == '.' || byte == '_' ||
        byte == '~') {
      encoded += c;
    } else {
      encoded += '%';
      encoded += kHexDigits[byte >> 4];
      encoded += kHexDigits[byte & 0x0F];
    }
  }
  return encoded;
}

inline const char *media_type(std::string_view path) {
  const std::string ext = media_rules::extension(path);
  if (ext == ".mp4" || ext == ".m4v")
    return "video/mp4";
  if (ext == ".png")
    return "image/png";
  if (ext == ".jpg" || ext == ".jpeg")
    return "image/jpeg";
  if (ext == ".gif")
    return "image/gif";
  if (ext == ".webp")
    return "image/webp";
  return "";
}

enum class Range { Whole, Part, Unsatisfiable };

inline bool digits(std::string_view text, long long *out) {
  if (text.empty() || text.size() > 18)
    return false;
  long long value = 0;
  for (const char c : text) {
    if (c < '0' || c > '9')
      return false;
    value = value * 10 + (c - '0');
  }
  *out = value;
  return true;
}

inline Range parse_range(std::string_view header, long long size, long long *first,
                         long long *last) {
  if (header.empty())
    return Range::Whole;
  constexpr std::string_view kUnit = "bytes=";
  if (!starts_with(header, kUnit))
    return Range::Unsatisfiable;
  std::string_view spec = header.substr(kUnit.size());
  while (!spec.empty() && spec.back() == ' ')
    spec.remove_suffix(1);
  const size_t dash = spec.find('-');
  if (dash == std::string_view::npos || spec.find(',') != std::string_view::npos)
    return Range::Unsatisfiable;
  const std::string_view from = spec.substr(0, dash);
  const std::string_view to = spec.substr(dash + 1);
  long long start = 0;
  long long end = 0;
  if (from.empty()) {
    if (!digits(to, &end) || end == 0 || size <= 0)
      return Range::Unsatisfiable;
    *first = end >= size ? 0 : size - end;
    *last = size - 1;
    return Range::Part;
  }
  if (!digits(from, &start) || start >= size)
    return Range::Unsatisfiable;
  if (to.empty()) {
    *first = start;
    *last = size - 1;
    return Range::Part;
  }
  if (!digits(to, &end) || end < start)
    return Range::Unsatisfiable;
  *first = start;
  *last = end >= size ? size - 1 : end;
  return Range::Part;
}

}
