#pragma once

#include "aniketos_ui/small_file.hpp"
#include "toolbox_i18n.hpp"

#include <cctype>
#include <string>
#include <vector>

namespace AniketosShell::TitleInfo {

inline bool Valid(const std::string &id) {
  if (id.size() != 9)
    return false;
  for (const char c : id) {
    if (!std::isalnum(static_cast<unsigned char>(c)))
      return false;
  }
  return true;
}

inline bool Usable(const std::string &id) {
  return Valid(id) && id.compare(0, 4, "NPXS") != 0;
}

inline std::string ReadName(const std::string &id) {
  if (!Valid(id))
    return {};
  std::string json;
  bool loaded = false;
  for (const char *path :
       {"/user/app/", "/user/appmeta/", "/user/appmeta/external/",
        "/system_data/priv/appmeta/",
        "/system_data/priv/appmeta/external/"}) {
    const std::string full =
        std::string(path) + id +
        (std::string(path) == "/user/app/" ? "/sce_sys/param.json"
                                           : "/param.json");
    if (AniketosUI::ReadSmallFile(full, 64 * 1024, json)) {
      loaded = true;
      break;
    }
  }
  if (!loaded)
    return {};
  const size_t key = json.find("\"titleName\"");
  if (key == std::string::npos)
    return {};
  const size_t colon = json.find(':', key + 11);
  if (colon == std::string::npos)
    return {};
  const size_t quote = json.find('"', colon + 1);
  if (quote == std::string::npos)
    return {};
  const auto hex4 = [&json](size_t at, unsigned int &out) {
    if (at > json.size() || json.size() - at < 4)
      return false;
    out = 0;
    for (size_t i = 0; i < 4; ++i) {
      const char h = json[at + i];
      out <<= 4;
      if (h >= '0' && h <= '9')
        out |= static_cast<unsigned int>(h - '0');
      else if (h >= 'a' && h <= 'f')
        out |= static_cast<unsigned int>(h - 'a' + 10);
      else if (h >= 'A' && h <= 'F')
        out |= static_cast<unsigned int>(h - 'A' + 10);
      else
        return false;
    }
    return true;
  };
  std::string name;
  for (size_t at = quote + 1; at < json.size(); ++at) {
    const char c = json[at];
    if (c == '"')
      return name;
    if (c != '\\') {
      name += c;
      continue;
    }
    if (++at >= json.size())
      return {};
    const char escape = json[at];
    if (escape == '"' || escape == '\\' || escape == '/') {
      name += escape;
    } else if (escape == 'b') {
      name += '\b';
    } else if (escape == 'f') {
      name += '\f';
    } else if (escape == 'n') {
      name += '\n';
    } else if (escape == 'r') {
      name += '\r';
    } else if (escape == 't') {
      name += '\t';
    } else if (escape == 'u') {
      unsigned int code = 0;
      if (!hex4(at + 1, code))
        return {};
      at += 4;
      if (code >= 0xd800 && code <= 0xdbff) {
        unsigned int low = 0;
        if (at + 6 >= json.size() || json[at + 1] != '\\' ||
            json[at + 2] != 'u' || !hex4(at + 3, low) || low < 0xdc00 ||
            low > 0xdfff)
          return {};
        code = 0x10000 + ((code - 0xd800) << 10) + (low - 0xdc00);
        at += 6;
      } else if (code >= 0xdc00 && code <= 0xdfff) {
        return {};
      }
      if (code < 0x80) {
        name += static_cast<char>(code);
      } else if (code < 0x800) {
        name += static_cast<char>(0xc0 | (code >> 6));
        name += static_cast<char>(0x80 | (code & 0x3f));
      } else if (code < 0x10000) {
        name += static_cast<char>(0xe0 | (code >> 12));
        name += static_cast<char>(0x80 | ((code >> 6) & 0x3f));
        name += static_cast<char>(0x80 | (code & 0x3f));
      } else {
        name += static_cast<char>(0xf0 | (code >> 18));
        name += static_cast<char>(0x80 | ((code >> 12) & 0x3f));
        name += static_cast<char>(0x80 | ((code >> 6) & 0x3f));
        name += static_cast<char>(0x80 | (code & 0x3f));
      }
    } else {
      return {};
    }
  }
  return {};
}

inline std::string WithName(const char *key, const std::string &name) {
  const std::string text = toolbox_i18n::tr(key);
  const size_t placeholder = text.find("%s");
  if (placeholder == std::string::npos)
    return text;
  return text.substr(0, placeholder) + name + text.substr(placeholder + 2);
}

inline std::string SqlList(const std::vector<std::string> &ids) {
  std::string out;
  for (const std::string &id : ids) {
    if (!Valid(id))
      continue;
    if (!out.empty())
      out += ',';
    out += '\'';
    out += id;
    out += '\'';
  }
  return out;
}

}
