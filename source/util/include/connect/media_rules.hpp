#pragma once

#include "connect/payload_rules.hpp"
#include "remote_apps.hpp"

#include <aniketos/distribution.h>

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>

namespace web::media_rules {

constexpr uint64_t kMiB = 1024ull * 1024ull;
constexpr size_t kMaxNameLength = 200;

struct Kind {
  const char *name;
  const char *folder;
  const char *exts[5];
  uint64_t max_size;
};

constexpr Kind kKinds[] = {
    {"video", ANIKETOS_DIST_DATA_ROOT "/ShellUI/videos", {".mp4", ".m4v"}, 4096 * kMiB},
    {"picture", ANIKETOS_DIST_DATA_ROOT "/ShellUI/background", {".png", ".jpg", ".jpeg"},
     32 * kMiB},
    {"avatar", ANIKETOS_DIST_DATA_ROOT "/ShellUI/avatars",
     {".gif", ".webp", ".png", ".jpg", ".jpeg"}, 8 * kMiB},
    {"icon", ANIKETOS_DIST_DATA_ROOT "/ShellUI/icons",
     {".gif", ".webp", ".png", ".jpg", ".jpeg"}, 2 * kMiB},
    {"particle", ANIKETOS_DIST_DATA_ROOT "/ShellUI/particles", {".png"}, 2 * kMiB},
    {"font", ANIKETOS_DIST_DATA_ROOT "/fonts", {".otf", ".ttf"}, 32 * kMiB},
};

inline const Kind *find_kind(std::string_view name) {
  for (const Kind &kind : kKinds)
    if (name == kind.name)
      return &kind;
  return nullptr;
}

inline const Kind *kind_for_folder(std::string_view folder) {
  for (const Kind &kind : kKinds)
    if (folder == kind.folder)
      return &kind;
  return nullptr;
}

inline std::string extension(std::string_view name) {
  const size_t dot = name.find_last_of('.');
  const size_t slash = name.find_last_of("/\\");
  if (dot == std::string_view::npos || (slash != std::string_view::npos && dot < slash))
    return {};
  std::string ext(name.substr(dot));
  for (char &c : ext)
    if (c >= 'A' && c <= 'Z')
      c = static_cast<char>(c - 'A' + 'a');
  return ext;
}

inline bool takes(const Kind &kind, std::string_view ext) {
  for (const char *known : kind.exts)
    if (known && ext == known)
      return true;
  return false;
}

inline std::string file_name(const Kind &kind, std::string_view raw) {
  std::string name = payload_rules::decoded_file_name(raw);
  if (name.empty() || name.size() > kMaxNameLength || name[0] == '.')
    return {};
  for (const char c : name)
    if (static_cast<unsigned char>(c) < 0x20 || c == 0x7F)
      return {};
  const std::string ext = extension(name);
  if (!takes(kind, ext))
    return {};
  if (std::strcmp(kind.name, "icon") == 0) {
    std::string stem = name.substr(0, name.size() - ext.size());
    for (char &c : stem)
      if (c >= 'a' && c <= 'z')
        c = static_cast<char>(c - 'a' + 'A');
    if (!remote_apps::valid_title_id(stem))
      return {};
    return stem + ext;
  }
  return name;
}

inline bool starts(const uint8_t *bytes, size_t size, size_t at, const char *magic,
                   size_t length) {
  return at <= size && length <= size - at &&
         std::memcmp(bytes + at, magic, length) == 0;
}

inline bool mp4_head(const uint8_t *b, size_t n) { return starts(b, n, 4, "ftyp", 4); }

inline bool png_head(const uint8_t *b, size_t n) {
  return starts(b, n, 0, "\x89PNG\r\n\x1a\n", 8);
}

inline bool jpeg_head(const uint8_t *b, size_t n) { return starts(b, n, 0, "\xff\xd8\xff", 3); }

inline bool gif_head(const uint8_t *b, size_t n) {
  return starts(b, n, 0, "GIF87a", 6) || starts(b, n, 0, "GIF89a", 6);
}

inline bool webp_head(const uint8_t *b, size_t n) {
  return starts(b, n, 0, "RIFF", 4) && starts(b, n, 8, "WEBP", 4);
}

inline bool font_head(const uint8_t *b, size_t n) {
  return starts(b, n, 0, "\x00\x01\x00\x00", 4) || starts(b, n, 0, "OTTO", 4) ||
         starts(b, n, 0, "true", 4);
}

using HeadCheck = bool (*)(const uint8_t *, size_t);

inline HeadCheck head_check(std::string_view ext) {
  if (ext == ".mp4" || ext == ".m4v")
    return mp4_head;
  if (ext == ".png")
    return png_head;
  if (ext == ".jpg" || ext == ".jpeg")
    return jpeg_head;
  if (ext == ".gif")
    return gif_head;
  if (ext == ".webp")
    return webp_head;
  if (ext == ".otf" || ext == ".ttf")
    return font_head;
  return nullptr;
}

inline bool font_preview_name(std::string_view name) {
  const Kind *font = find_kind("font");
  if (!font || name.empty() || name.size() > kMaxNameLength || name[0] == '.' ||
      name.find('/') != std::string_view::npos ||
      name.find('\\') != std::string_view::npos)
    return false;
  for (const char c : name)
    if (static_cast<unsigned char>(c) < 0x20 || c == 0x7F)
      return false;
  return takes(*font, extension(name));
}

}
