#pragma once

#include "aniketos_shell/system_ui/avatar_image.hpp"

#include <cctype>
#include <cstdint>
#include <string>

namespace GameIconUri {

constexpr uint64_t kMaxDecodedBytes = 16 * 1024 * 1024;

inline bool IsTitleId(const std::string &text) {
  if (text.size() != 9)
    return false;
  for (size_t i = 0; i < 4; ++i) {
    const unsigned char ch = static_cast<unsigned char>(text[i]);
    if (ch < 'A' || ch > 'Z')
      return false;
  }
  for (size_t i = 4; i < 9; ++i) {
    const unsigned char ch = static_cast<unsigned char>(text[i]);
    if (!std::isdigit(ch))
      return false;
  }
  return true;
}

inline std::string TitleId(const std::string &uri) {
  const std::string path = uri.substr(0, uri.find_first_of("?#"));
  const size_t slash = path.rfind('/');
  if (slash == std::string::npos || slash == 0)
    return {};
  std::string lowerName = path.substr(slash + 1);
  for (char &ch : lowerName)
    ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
  const size_t parentSlash = path.rfind('/', slash - 1);
  const size_t parentBegin =
      parentSlash == std::string::npos ? 0 : parentSlash + 1;
  const std::string parent = path.substr(parentBegin, slash - parentBegin);
  if (lowerName.compare(0, 5, "icon0") == 0) {
    if (IsTitleId(parent))
      return parent;
    if (parent != "sce_sys" || parentSlash == std::string::npos ||
        parentSlash == 0)
      return {};
    const size_t ownerSlash = path.rfind('/', parentSlash - 1);
    const size_t ownerBegin =
        ownerSlash == std::string::npos ? 0 : ownerSlash + 1;
    const std::string owner =
        path.substr(ownerBegin, parentSlash - ownerBegin);
    return IsTitleId(owner) ? owner : std::string();
  }
  if (lowerName.size() > 10 &&
      (lowerName[9] == '.' || lowerName.compare(9, 5, "_fit.") == 0)) {
    std::string stem = path.substr(slash + 1, 9);
    for (char &ch : stem)
      ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
    if ((parent == "icons" || parent == "cache") && IsTitleId(stem))
      return stem;
  }
  const std::string own = path.substr(slash + 1, 9);
  return lowerName.size() >= 15 && lowerName.compare(9, 6, "_icon0") == 0 &&
                 IsTitleId(own)
             ? own
             : std::string();
}

inline bool Plays(const AvatarImage::Info &info) {
  if (info.frames < 2 || info.width <= 0 || info.height <= 0 ||
      AvatarImage::Check(info) != AvatarImage::Problem::None)
    return false;
  const uint64_t decoded = static_cast<uint64_t>(info.width) *
                           static_cast<uint64_t>(info.height) * 4 *
                           static_cast<uint64_t>(info.frames);
  return decoded <= kMaxDecodedBytes;
}

}
