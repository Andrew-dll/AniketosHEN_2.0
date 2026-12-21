#pragma once

#include <cstdint>
#include <string>

#include <aniketos/payload_catalog.hpp>
#include <aniketos/payload_catalog_policy.hpp>

namespace aniketos::payload_center {

struct InstallRequest {
  std::string source_id;
  std::string source_url;
  std::string source_name;
  std::string item_id;
  std::string name;
  std::string filename;
  std::string url;
  std::string checksum;
  std::string version;
  std::string last_update;
  std::string category;
  std::string icon_key;
  std::string match_key;
  bool has_checksum = false;
  bool replace = false;
  bool from_url = false;
};

struct InstallResult {
  bool ok = false;
  std::string error;
  std::string path;
  std::string identity;
};

inline std::string validate_install_request(const InstallRequest &request) {
  namespace catalog = aniketos::payload_catalog;
  const bool url_valid =
      catalog::valid_url(request.url) && catalog::is_https_url(request.url);
  if (!url_valid || request.name.empty())
    return "rejected";
  if (request.has_checksum && !catalog::valid_checksum(request.checksum))
    return "hash";
  if (request.filename.size() > catalog::kMaxFilename ||
      (!request.filename.empty() &&
       !catalog::valid_filename(request.filename)))
    return "rejected";
  return {};
}

using InstallProgressFn = void (*)(const char *phase, uint64_t completed,
                                   uint64_t total, void *user);
using InstallCancelFn = bool (*)(void *user);

InstallResult install_payload(const InstallRequest &request,
                              InstallProgressFn progress, void *progress_user,
                              InstallCancelFn cancelled, void *cancel_user);

InstallResult remove_payload_by_identity(const std::string &identity);

}
