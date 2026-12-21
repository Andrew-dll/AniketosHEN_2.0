#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>

#include "onion_cjson.hpp"

namespace X5Guard::Dumper {

struct Payload {
  size_t offset = 0;
  size_t size = 0;
  const char *format = "raw";
  const char *extension = ".bin";
};

inline uint32_t ReadU32(const unsigned char *bytes) {
  return static_cast<uint32_t>(bytes[0]) |
         static_cast<uint32_t>(bytes[1]) << 8 |
         static_cast<uint32_t>(bytes[2]) << 16 |
         static_cast<uint32_t>(bytes[3]) << 24;
}

inline Payload Inspect(const unsigned char *data, size_t size) {
  Payload payload;
  payload.size = size;
  if (data && size >= 0x28 && std::memcmp(data, "RNPSHEDR", 8) == 0) {
    const size_t offset = ReadU32(data + 0x1c);
    const size_t plain = ReadU32(data + 0x24);
    if (offset >= 0x28 && offset < size) {
      payload.offset = offset;
      payload.size = plain && plain <= size - offset ? plain : size - offset;
    }
  }

  static const unsigned char kRamMagic[4] = {0xe5, 0xd1, 0x0b, 0xfb};
  static const unsigned char kHermesMagic[8] = {
      0xc6, 0x1f, 0xbc, 0x03, 0xc1, 0x03, 0x19, 0x1f};
  const unsigned char *bytes =
      data && payload.offset != 0 ? data + payload.offset : nullptr;
  if (!bytes)
    return payload;
  if (payload.size >= 4 && std::memcmp(bytes, kRamMagic, 4) == 0) {
    payload.format = "ram-bundle";
    payload.extension = ".rambundle";
  } else if (payload.size >= 8 && std::memcmp(bytes, kHermesMagic, 8) == 0) {
    payload.format = "hermes";
    payload.extension = ".hbc";
  } else {
    payload.format = "js";
    payload.extension = ".js";
  }
  return payload;
}

inline std::string FileName(const std::string &app) {
  const std::string name = app.substr(0, app.find(" ["));
  std::string out;
  for (char c : name) {
    const bool keep = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                      (c >= '0' && c <= '9') || c == '-' || c == '.';
    if (keep)
      out += c;
    else if (!out.empty() && out.back() != '_')
      out += '_';
  }
  if (out.size() > 64)
    out.resize(64);
  while (!out.empty() && (out.back() == '_' || out.back() == '.'))
    out.pop_back();
  return out.empty() ? "unknown" : out;
}

inline std::string TitleId(const std::string &app) {
  const std::string name = app.substr(0, app.find(" ["));
  for (size_t open = name.find('('); open != std::string::npos;
       open = name.find('(', open + 1)) {
    if (name.size() - open < 11 || name[open + 10] != ')')
      continue;
    bool valid = true;
    for (size_t i = 0; i < 9 && valid; i++) {
      const char c = name[open + 1 + i];
      valid = i < 4 ? (c >= 'A' && c <= 'Z') : (c >= '0' && c <= '9');
    }
    if (valid)
      return name.substr(open + 1, 9);
  }
  return std::string();
}

struct Manifest {
  std::string name;
  std::string version;
  std::string rnps;
  std::string commit;
};

inline bool ParseManifest(const char *text, size_t length, Manifest *out) {
  if (!out)
    return false;

  onion_cjson::Root root(text, length);
  const char *name = onion_cjson::string_item(root.get(), "applicationName");
  const char *version =
      onion_cjson::string_item(root.get(), "applicationVersion");
  if (!name || !*name || !version || !*version)
    return false;

  out->name = name;
  out->version = version;
  out->rnps = onion_cjson::string_item(
      root.get(), "reactNativePlaystationVersion", "");
  out->commit = onion_cjson::string_item(root.get(), "commitHash", "");
  return true;
}

inline std::string VersionedName(const Manifest &manifest,
                                 const std::string &title) {
  return FileName(manifest.name + " " + title + " " + manifest.version);
}

}
