/* Copyright (C) 2026 AniketosHEN
 *
 * GPL-3.0-or-later. Adapted from nexHEN daemon/source/plugins.cpp
 * (Copyright (C) 2026 ItsJokerZz): per-title plugins.ini autoload and
 * raw ELF module staging.
 */
#include "aniketos_backend/aniketos_plugin_autoload.hpp"

#include "aniketos_backend/aniketos_backend_compat.hpp"
#include "aniketos_backend/aniketos_package.hpp"
#include "aniketos_backend/aniketos_plugin_rules.hpp"
#include "aniketos_backend/aniketos_self_image.hpp"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <fcntl.h>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <utility>
#include <vector>

namespace aniketos::daemon::backend {
namespace {

bool read_file_bytes(const std::string &path, std::vector<uint8_t> &data) {
  data.clear();
  const int fd = open(path.c_str(), O_RDONLY);
  if (fd < 0)
    return false;
  struct stat st {};
  bool ok = fstat(fd, &st) == 0 && S_ISREG(st.st_mode) && st.st_size > 0;
  if (ok) {
    data.resize(static_cast<size_t>(st.st_size));
    ok = read_all(fd, data.data(), data.size()) == data.size();
  }
  close(fd);
  if (!ok)
    data.clear();
  return ok;
}

void make_plugin_executable(const std::string &path) {
  struct stat info {};
  if (stat(path.c_str(), &info) != 0 || !S_ISREG(info.st_mode) ||
      (info.st_mode & 0111) == 0111)
    return;
  (void)chmod(path.c_str(), (info.st_mode & 07777) | 0111);
}

bool usable_file(const std::string &path) {
  struct stat st {};
  return stat(path.c_str(), &st) == 0 && S_ISREG(st.st_mode) &&
         st.st_size > 0;
}

bool stage_plugin_module(const std::string &source_path,
                         std::string &target_path) {
  target_path.clear();
  std::vector<uint8_t> image;
  if (!read_file_bytes(source_path, image))
    return false;

  const std::string file_name = base_name(source_path);
  const bool is_elf =
      image.size() >= 4 && std::memcmp(image.data(), "\177ELF", 4) == 0;
  std::vector<uint8_t> staged_image;
  if (is_elf) {
    if (!elf_is_module(image.data(), image.size()) ||
        !elf_to_fself(image.data(), image.size(), staged_image))
      return false;
  } else {
    staged_image = std::move(image);
  }
  target_path = std::string(kStagedPluginsDir) + file_name;
  if (!write_asset(target_path.c_str(), staged_image.data(),
                   staged_image.size())) {
    target_path.clear();
    return false;
  }
  return true;
}

}

void init_plugin_backend() {
  (void)mkdir(kPluginsDir, 0777);
  (void)mkdir(kStagedPluginsDir, 0777);
  init_plugins_ini();
}

AutoloadPlan plan_autoload_plugins(std::string_view title_id) {
  AutoloadPlan plan;
  if (!plugins_ini_uses_aniketos_rules())
    return plan;
  const std::string title(title_id);
  for (const plugin_binding &binding : plugin_bindings()) {
    if (!plugin_auto(&binding, title))
      continue;
    const std::string &path = binding.path;
    if (path.empty() || path.front() != '/' || !usable_file(path))
      continue;
    const std::string file_name = base_name(path);
    const std::string extension = file_extension(file_name);
    if (extension != ".prx" && extension != ".sprx" &&
        extension != ".self" && extension != ".elf")
      continue;
    std::vector<uint8_t> image;
    if (!read_file_bytes(path, image))
      continue;
    const bool is_elf =
        image.size() >= 4 && std::memcmp(image.data(), "\177ELF", 4) == 0;
    if (is_elf && !elf_is_module(image.data(), image.size())) {
      make_plugin_executable(path);
      plan.elfs.push_back(path);
      continue;
    }
    if (!is_elf && extension == ".elf")
      continue;
    std::string staged_path;
    if (!stage_plugin_module(path, staged_path))
      continue;
    make_plugin_executable(staged_path);
    ::aniketos::sprx::SprxManifestEntry entry;
    entry.id = file_name;
    entry.path = staged_path;
    entry.enabled = true;
    entry.auto_start = true;
    entry.exact_title_ids.push_back(title);
    entry.source = kPluginsIniPath;
    plan.modules.push_back(std::move(entry));
  }
  return plan;
}

}
