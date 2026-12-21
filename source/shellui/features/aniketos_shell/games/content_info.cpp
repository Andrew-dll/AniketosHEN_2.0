#include "aniketos_shell/games/content_info.hpp"

#include "aniketos_shell/home/title_info.hpp"
#include "aniketos_shell/rn_scripts/js_string.hpp"
#include "toolbox_i18n.hpp"
#include <cctype>
#include <dirent.h>
#include <fcntl.h>
#include <string>
#include <unistd.h>

namespace ContentInfo {
namespace {

constexpr const char kStar[] = "\xE2\x98\x85 ";

std::string mount_links() {
  std::string out;
  DIR *dir = opendir("/user/app");
  if (!dir)
    return "{}";
  while (dirent *entry = readdir(dir)) {
    const std::string id = entry->d_name;
    if (!AniketosShell::TitleInfo::Valid(id))
      continue;
    const std::string path = "/user/app/" + id + "/mount.lnk";
    const int fd = open(path.c_str(), O_RDONLY);
    if (fd < 0)
      continue;
    char text[512];
    const ssize_t length = read(fd, text, sizeof(text) - 1);
    close(fd);
    if (length <= 0)
      continue;
    std::string target(text, static_cast<size_t>(length));
    while (!target.empty() &&
           (target.back() == '\0' ||
            std::isspace(static_cast<unsigned char>(target.back()))))
      target.pop_back();
    if (target.empty() || target[0] != '/')
      continue;
    if (!out.empty())
      out += ", ";
    out += JsString(id) + ": " + JsString(target);
  }
  closedir(dir);
  return "{" + out + "}";
}

}

const char *InjectedScript() {
  static const char script[] =
#include "../rn_scripts/content_info_inject_js.inc"
      ;
  return script;
}

std::string ScriptConfig() {
  const auto label = [](const char *key) {
    return JsString(std::string(kStar) + toolbox_i18n::tr(key));
  };
  const auto text = [](const char *key) {
    return JsString(toolbox_i18n::tr(key));
  };
  return "globalThis.__aniketosInfo = {labels: {"
         "titleId: " + label("content_info.title_id") +
         ", contentId: " + label("content_info.content_id") +
         ", region: " + label("content_info.region") +
         ", platform: " + label("content_info.platform") +
         ", masterVersion: " + label("content_info.master_version") +
         ", systemVersion: " + label("content_info.system_version") +
         ", sdkVersion: " + label("content_info.sdk_version") +
         ", path: " + label("content_info.path") +
         ", mountedFrom: " + label("content_info.mounted_from") +
         ", metadataPath: " + label("content_info.metadata_path") +
         ", installed: " + label("content_info.installed") +
         ", lastUsed: " + label("content_info.last_used") +
         "}, regions: {"
         "U: " + text("content_info.region.america") +
         ", E: " + text("content_info.region.europe") +
         ", J: " + text("content_info.region.japan") +
         ", H: " + text("content_info.region.asia") +
         "}, links: " + mount_links() + "};";
}

}
