#include "aniketos_shell/home/package_files.hpp"

#include "aniketos_ui/small_file.hpp"
#include "hooked_funcs.hpp"
#include "pkg_meta.hpp"
#include "toolbox_i18n.hpp"
#include "x5guard/diag.hpp"

#include <aniketos/distribution.h>
#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <ps5/kernel.h>
#include <strings.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <unistd.h>

namespace PackageFiles {
namespace {

constexpr size_t kMaxPackages = 40;
constexpr size_t kMaxPackageTitle = 127;
constexpr const char *kPackageIcons =
    ANIKETOS_DIST_USER_DATA_ROOT "/ShellUI/PackageIcons";

bool is_package(const char *name) {
  const size_t length = std::strlen(name);
  return length > 4 && name[0] != '.' &&
         strcasecmp(name + length - 4, ".pkg") == 0;
}

bool directory_has_entries(const std::string &folder) {
  DIR *dir = opendir(folder.c_str());
  if (!dir)
    return false;
  bool any = false;
  while (const dirent *entry = readdir(dir)) {
    if (std::strcmp(entry->d_name, ".") != 0 &&
        std::strcmp(entry->d_name, "..") != 0) {
      any = true;
      break;
    }
  }
  closedir(dir);
  return any;
}

std::string drive_summary(const std::string &folder) {
  struct statfs info {};
  if (statfs(folder.c_str(), &info) != 0 || info.f_blocks == 0)
    return {};
  const double gigabytes = static_cast<double>(info.f_blocks) *
                           static_cast<double>(info.f_bsize) /
                           (1024.0 * 1024.0 * 1024.0);
  char text[64];
  std::snprintf(text, sizeof(text), gigabytes >= 100.0 ? "%.0f GB %s"
                                                         : "%.1f GB %s",
                gigabytes, info.f_fstypename);
  return text;
}

void add_drive(std::vector<Place> &places, const std::string &folder,
               std::string shown) {
  if (!directory_has_entries(folder))
    return;
  const std::string summary = drive_summary(folder);
  if (!summary.empty())
    shown += "  (" + summary + ")";
  places.push_back({folder, shown, 0, true, {}});
}

std::vector<Place> find_places() {
  std::vector<Place> places;
  places.push_back({"/user/data", "/data", 0, false, {}});
  places.push_back({"/user/data/pkg", "/data/pkg", 1, false, {}});
  for (int drive = 0; drive < 8; ++drive)
    add_drive(places, "/usb" + std::to_string(drive),
              "USB " + std::to_string(drive));
  for (int drive = 0; drive < 2; ++drive)
    add_drive(places, "/mnt/ext" + std::to_string(drive),
              "M.2 / HDD " + std::to_string(drive));
  return places;
}

void collect_packages(const std::string &folder, int depth,
                      std::vector<std::string> &found) {
  DIR *dir = opendir(folder.c_str());
  if (!dir)
    return;
  std::vector<std::string> files;
  std::vector<std::string> folders;
  while (const dirent *entry = readdir(dir)) {
    if (entry->d_name[0] == '.')
      continue;
    const std::string path = folder + "/" + entry->d_name;
    if (is_package(entry->d_name)) {
      files.push_back(path);
      continue;
    }
    if (depth <= 0)
      continue;
    bool is_folder = entry->d_type == DT_DIR;
    if (entry->d_type == DT_UNKNOWN) {
      struct stat info {};
      is_folder = stat(path.c_str(), &info) == 0 && S_ISDIR(info.st_mode);
    }
    if (is_folder)
      folders.push_back(path);
  }
  closedir(dir);
  std::sort(files.begin(), files.end());
  std::sort(folders.begin(), folders.end());
  for (const std::string &path : files) {
    if (found.size() >= kMaxPackages)
      break;
    found.push_back(path);
  }
  for (const std::string &path : folders) {
    if (found.size() >= kMaxPackages)
      break;
    collect_packages(path, depth - 1, found);
  }
}

struct MetaInfo {
  const char *uri;
  const char *ex_uri;
  const char *playgo_scenario_id;
  const char *content_id;
  const char *content_name;
  const char *icon_url;
  uint32_t slot;
  uint32_t is_playgo;
  uint64_t pad[7];
};

struct SceAppInstallPkgInfo {
  char content_id[48];
  int content_type;
  int content_platform;
};

struct PlayGoInfo {
  char languages[30][8];
  char playgo_scenario_ids[64][3];
  char content_ids[64][48];
  uint8_t unknown[6480];
};

static_assert(offsetof(MetaInfo, slot) == 0x30, "MetaInfo layout");
static_assert(sizeof(MetaInfo) == 0x70, "MetaInfo layout");
static_assert(sizeof(SceAppInstallPkgInfo) == 56, "PkgInfo layout");
static_assert(sizeof(PlayGoInfo) == 0x2700, "PlayGoInfo layout");

void *find_symbol(uint32_t module, const char *name) {
  const intptr_t address = kernel_dynlib_dlsym(-1, module, name);
  return address > 0 ? reinterpret_cast<void *>(address) : nullptr;
}

uint32_t resolve_app_inst_util_module() {
  uint32_t module = 0;
  if (kernel_dynlib_handle(getpid(), "libSceAppInstUtil.sprx", &module) == 0)
    return module;
  uint32_t kernel = 0;
  if (kernel_dynlib_handle(getpid(), "libkernel_sys.sprx", &kernel) != 0 &&
      kernel_dynlib_handle(getpid(), "libkernel.sprx", &kernel) != 0)
    return 0;
  using LoadStartModule = int (*)(const char *, size_t, const void *,
                                  uint32_t, void *, int *);
  const auto load_start_module = reinterpret_cast<LoadStartModule>(
      find_symbol(kernel, "sceKernelLoadStartModule"));
  if (!load_start_module)
    return 0;
  const int loaded = load_start_module(
      "/system/common/lib/libSceAppInstUtil.sprx", 0, nullptr, 0, nullptr,
      nullptr);
  return loaded > 0 ? static_cast<uint32_t>(loaded) : 0;
}

using pkg_meta::le32;

std::string sfo_title(const std::vector<uint8_t> &sfo) {
  if (sfo.size() < 20 || std::memcmp(sfo.data(), "\0PSF", 4) != 0)
    return {};
  const size_t keys_offset = le32(&sfo[8]);
  const size_t values_offset = le32(&sfo[12]);
  const uint32_t count = le32(&sfo[16]);
  for (uint32_t index = 0; index < count; ++index) {
    const size_t row = 20 + size_t{index} * 16;
    if (row + 16 > sfo.size())
      break;
    const size_t key = keys_offset + (sfo[row] | (sfo[row + 1] << 8));
    if (key + 6 > sfo.size() || std::memcmp(&sfo[key], "TITLE", 6) != 0)
      continue;
    const size_t value = values_offset + le32(&sfo[row + 12]);
    const uint32_t length = le32(&sfo[row + 4]);
    if (value > sfo.size() || length > sfo.size() - value)
      return {};
    const char *text = reinterpret_cast<const char *>(sfo.data()) + value;
    return std::string(text, strnlen(text, length));
  }
  return {};
}

size_t json_value(const std::string &json, const std::string &key,
                  size_t from) {
  const std::string quoted = "\"" + key + "\"";
  for (size_t at = json.find(quoted, from); at != std::string::npos;
       at = json.find(quoted, at + 1)) {
    const size_t colon = json.find_first_not_of(" \t\r\n", at + quoted.size());
    if (colon != std::string::npos && json[colon] == ':')
      return json.find_first_not_of(" \t\r\n", colon + 1);
  }
  return std::string::npos;
}

int hex_value(char digit) {
  if (digit >= '0' && digit <= '9')
    return digit - '0';
  if (digit >= 'a' && digit <= 'f')
    return digit - 'a' + 10;
  if (digit >= 'A' && digit <= 'F')
    return digit - 'A' + 10;
  return -1;
}

bool read_hex4(const std::string &json, size_t at, uint32_t *out) {
  if (at > json.size() || json.size() - at < 4)
    return false;
  uint32_t value = 0;
  for (size_t index = 0; index < 4; ++index) {
    const int digit = hex_value(json[at + index]);
    if (digit < 0)
      return false;
    value = (value << 4) | static_cast<uint32_t>(digit);
  }
  *out = value;
  return true;
}

void append_utf8(std::string &text, uint32_t code) {
  if (code < 0x80) {
    text.push_back(static_cast<char>(code));
  } else if (code < 0x800) {
    text.push_back(static_cast<char>(0xC0 | (code >> 6)));
    text.push_back(static_cast<char>(0x80 | (code & 0x3F)));
  } else if (code < 0x10000) {
    text.push_back(static_cast<char>(0xE0 | (code >> 12)));
    text.push_back(static_cast<char>(0x80 | ((code >> 6) & 0x3F)));
    text.push_back(static_cast<char>(0x80 | (code & 0x3F)));
  } else {
    text.push_back(static_cast<char>(0xF0 | (code >> 18)));
    text.push_back(static_cast<char>(0x80 | ((code >> 12) & 0x3F)));
    text.push_back(static_cast<char>(0x80 | ((code >> 6) & 0x3F)));
    text.push_back(static_cast<char>(0x80 | (code & 0x3F)));
  }
}

std::string json_string(const std::string &json, size_t at) {
  if (at >= json.size() || json[at] != '"')
    return {};
  std::string text;
  for (size_t index = at + 1; index < json.size(); ++index) {
    const unsigned char letter = static_cast<unsigned char>(json[index]);
    if (letter == '"')
      return text;
    if (letter < 0x20)
      return {};
    if (letter != '\\') {
      text += static_cast<char>(letter);
      continue;
    }
    if (++index == json.size())
      return {};
    const char escaped = json[index];
    switch (escaped) {
    case '"':
    case '\\':
    case '/':
      text += escaped;
      break;
    case 'b':
      text += '\b';
      break;
    case 'f':
      text += '\f';
      break;
    case 'n':
      text += '\n';
      break;
    case 'r':
      text += '\r';
      break;
    case 't':
      text += '\t';
      break;
    case 'u': {
      uint32_t code = 0;
      if (!read_hex4(json, index + 1, &code))
        return {};
      index += 4;
      if (code >= 0xD800 && code <= 0xDBFF) {
        uint32_t low = 0;
        if (index + 6 >= json.size() || json[index + 1] != '\\' ||
            json[index + 2] != 'u' || !read_hex4(json, index + 3, &low) ||
            low < 0xDC00 || low > 0xDFFF)
          return {};
        index += 6;
        code = 0x10000 + ((code - 0xD800) << 10) + (low - 0xDC00);
      } else if (code >= 0xDC00 && code <= 0xDFFF) {
        return {};
      }
      if (code == 0)
        return {};
      append_utf8(text, code);
      break;
    }
    default:
      return {};
    }
  }
  return {};
}

std::string json_title(const std::string &json) {
  const size_t names = json_value(json, "localizedParameters", 0);
  if (names == std::string::npos)
    return {};
  const std::string language =
      json_string(json, json_value(json, "defaultLanguage", names));
  const size_t own =
      language.empty() ? std::string::npos : json_value(json, language, names);
  return json_string(
      json,
      json_value(json, "titleName", own == std::string::npos ? names : own));
}

bool write_all(int fd, const uint8_t *data, size_t size) {
  while (size > 0) {
    const ssize_t written = write(fd, data, size);
    if (written < 0) {
      if (errno == EINTR)
        continue;
      return false;
    }
    if (written == 0)
      return false;
    data += written;
    size -= static_cast<size_t>(written);
  }
  return true;
}

std::string store_package_icon(const std::string &content_id,
                               const std::vector<uint8_t> &png) {
  if (!pkg_meta::is_png(png) || content_id.size() < 16)
    return {};
  const std::string title_id = content_id.substr(7, 9);
  for (const char letter : title_id) {
    if (!std::isalnum(static_cast<unsigned char>(letter)))
      return {};
  }
  (void)mkdir(ANIKETOS_DIST_USER_DATA_ROOT "/ShellUI", 0777);
  (void)mkdir(kPackageIcons, 0777);
  const std::string icon = std::string(kPackageIcons) + "/" + title_id + ".png";
  const int fd = open(icon.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0666);
  if (fd < 0)
    return {};
  const bool written = write_all(fd, png.data(), png.size());
  const bool closed = close(fd) == 0;
  if (!written || !closed) {
    unlink(icon.c_str());
    return {};
  }
  return icon;
}

void read_package(const std::string &path, std::string &title,
                  std::string &icon) {
  const int fd = open(path.c_str(), O_RDONLY);
  if (fd < 0)
    return;
  const pkg_meta::ReadAt read = pkg_meta::fd_reader(fd);
  const pkg_meta::Table table = pkg_meta::read_table(read);
  title = sfo_title(
      pkg_meta::entry(read, table, pkg_meta::kSfo, pkg_meta::kMaxMeta));
  if (title.empty()) {
    const std::vector<uint8_t> json =
        pkg_meta::entry(read, table, pkg_meta::kParamJson, pkg_meta::kMaxMeta);
    title = json_title(std::string(json.begin(), json.end()));
  }
  const std::vector<uint8_t> png =
      pkg_meta::entry(read, table, pkg_meta::kIcon, pkg_meta::kMaxIcon);
  close(fd);
  if (title.size() > kMaxPackageTitle) {
    size_t end = kMaxPackageTitle;
    while (end > 0 && (static_cast<uint8_t>(title[end]) & 0xC0) == 0x80)
      --end;
    title.resize(end);
  }
  const std::string content_id = pkg_meta::content_id(table);
  if (!content_id.empty())
    icon = store_package_icon(content_id, png);
}

}

Listing Find() {
  Listing listing;
  listing.places = find_places();
  for (Place &place : listing.places) {
    std::vector<std::string> found;
    collect_packages(place.folder, place.depth, found);
    for (const std::string &path : found) {
      place.packages.push_back(static_cast<int>(listing.packages.size()));
      listing.packages.push_back(path);
    }
  }
  return listing;
}

std::string Label(const std::string &place, const std::string &path) {
  return path.size() > place.size() + 1 ? path.substr(place.size() + 1) : path;
}

int Install(const std::string &path) {
  X5Guard::Diag::Scope scope("PackageInstall");
  const uint32_t module = resolve_app_inst_util_module();
  if (!X5Guard::Diag::Note(X5Guard::Diag::Kind::Symbol, "libSceAppInstUtil.sprx",
                           module != 0, "not loaded and could not be loaded"))
    return -1;
  using InitializeFn = int (*)();
  using InstallFn = int (*)(MetaInfo *, SceAppInstallPkgInfo *, PlayGoInfo *);
  const auto initialize = reinterpret_cast<InitializeFn>(
      find_symbol(module, "sceAppInstUtilInitialize"));
  const auto install = reinterpret_cast<InstallFn>(
      find_symbol(module, "sceAppInstUtilInstallByPackage"));
  X5Guard::Diag::Note(X5Guard::Diag::Kind::Symbol,
                      "libSceAppInstUtil: sceAppInstUtilInitialize",
                      initialize != nullptr);
  X5Guard::Diag::Note(X5Guard::Diag::Kind::Symbol,
                      "libSceAppInstUtil: sceAppInstUtilInstallByPackage",
                      install != nullptr);
  if (!initialize || !install)
    return -1;
  initialize();
  const std::string system_path =
      path.rfind("/usb", 0) == 0 ? "/mnt" + path : path;
  const std::string name = AniketosUI::FileName(path);
  std::string title;
  std::string icon;
  read_package(path, title, icon);
  static PlayGoInfo playgo;
  std::memset(&playgo, 0, sizeof(playgo));
  SceAppInstallPkgInfo package = {};
  MetaInfo meta = {};
  meta.uri = system_path.c_str();
  meta.ex_uri = "";
  meta.playgo_scenario_id = "";
  meta.content_id = "";
  meta.content_name = title.empty() ? name.c_str() : title.c_str();
  meta.icon_url = icon.c_str();
  return install(&meta, &package, &playgo);
}

int Start(const std::string &path) {
  const int result = Install(path);
  const std::string name = AniketosUI::FileName(path);
  if (result == 0)
    notify(toolbox_i18n::tr("home_menu.packages.started"), name.c_str());
  else
    notify(toolbox_i18n::tr("home_menu.packages.failed"), name.c_str(),
           static_cast<unsigned>(result));
  return result;
}

}
