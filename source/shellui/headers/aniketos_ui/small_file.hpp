#pragma once

#include <cstddef>
#include <cstdio>
#include <string>

namespace AniketosUI {

inline bool ReadSmallFile(const std::string &path, std::size_t max_bytes,
                          std::string &out) {
  std::FILE *file = std::fopen(path.c_str(), "rb");
  if (!file)
    return false;
  out.assign(max_bytes, '\0');
  const std::size_t bytes = std::fread(out.data(), 1, out.size(), file);
  const bool failed = std::ferror(file) != 0;
  std::fclose(file);
  if (failed) {
    out.clear();
    return false;
  }
  out.resize(bytes);
  return true;
}

inline std::string FileName(const std::string &path) {
  const std::size_t slash = path.rfind('/');
  return slash == std::string::npos ? path : path.substr(slash + 1);
}

}
