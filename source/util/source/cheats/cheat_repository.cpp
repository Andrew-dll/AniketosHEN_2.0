#include "cheats/cheat_repository.hpp"

#include <aniketos/fs.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <strings.h>
#include <sys/stat.h>

#include <utility>

#include "cheats/cheat_engine.h"
#include "cheats/i_cheat_parser.hpp"
#include "cheats/runtime.h"

namespace aniketos::cheats {

namespace {

void uppercaseAscii(char *value) {
  for (size_t i = 0; value[i] != '\0'; ++i) {
    value[i] =
        static_cast<char>(std::toupper(static_cast<unsigned char>(value[i])));
  }
}

int64_t statMtimeNsec(const struct stat &st) {
#if defined(__APPLE__)
  return static_cast<int64_t>(st.st_mtimespec.tv_nsec);
#else
  return static_cast<int64_t>(st.st_mtim.tv_nsec);
#endif
}

int64_t statCtimeNsec(const struct stat &st) {
#if defined(__APPLE__)
  return static_cast<int64_t>(st.st_ctimespec.tv_nsec);
#else
  return static_cast<int64_t>(st.st_ctim.tv_nsec);
#endif
}

void fillSignature(FileSignature &out, const std::string &path,
                   const struct stat &st) {
  out.path = path;
  out.size = static_cast<uint64_t>(st.st_size);
  out.inode = static_cast<uint64_t>(st.st_ino);
  out.mtime = static_cast<int64_t>(st.st_mtime);
  out.mtime_nsec = statMtimeNsec(st);
  out.ctime = static_cast<int64_t>(st.st_ctime);
  out.ctime_nsec = statCtimeNsec(st);
}

bool cheatDirectoryAvailable() {
  struct stat st {};
  return ::stat(ANIKETOS_CHEATS_DIR, &st) == 0 && S_ISDIR(st.st_mode);
}

bool isRegularEntry(const char *directory, const struct dirent *entry) {
#ifdef DT_DIR
  if (entry->d_type == DT_DIR) {
    return false;
  }
#endif
#ifdef DT_REG
  if (entry->d_type == DT_REG) {
    return true;
  }
#endif

  char path[512];
  const int written =
      std::snprintf(path, sizeof(path), "%s/%s", directory, entry->d_name);
  if (written < 0 || static_cast<size_t>(written) >= sizeof(path)) {
    return false;
  }
  struct stat st {};
  return ::stat(path, &st) == 0 && S_ISREG(st.st_mode);
}

struct ScannedCandidate {
  aniketos_cheat_filename_t parts{};
  std::string name;
};

std::vector<ScannedCandidate> scanMatchingPaths(const char *title_id,
                                                const std::string &version,
                                                const char *process) {
  std::vector<ScannedCandidate> matches;
  DIR *directory = ::opendir(ANIKETOS_CHEATS_DIR);
  if (directory == nullptr) {
    return matches;
  }

  while (const struct dirent *entry = ::readdir(directory)) {
    if (entry->d_name[0] == '.') {
      continue;
    }
    aniketos_cheat_filename_t parts{};
    if (aniketos_cheat_parse_filename(entry->d_name, &parts) < 0) {
      continue;
    }
    if (strcasecmp(parts.title_id, title_id) != 0 ||
        std::strcmp(parts.version, version.c_str()) != 0) {
      continue;
    }
    if (!isRegularEntry(ANIKETOS_CHEATS_DIR, entry)) {
      continue;
    }
    if (process != nullptr &&
        !aniketos_cheat_filename_compatible(&parts, process)) {
      continue;
    }
    matches.push_back({parts, entry->d_name});
  }
  ::closedir(directory);
  std::sort(matches.begin(), matches.end(),
            [](const ScannedCandidate &lhs, const ScannedCandidate &rhs) {
              return aniketos_cheat_filename_compare(
                         &lhs.parts, lhs.name.c_str(), &rhs.parts,
                         rhs.name.c_str()) < 0;
            });
  return matches;
}

std::vector<CheatSourceDescriptor> toDescriptors(
    const std::vector<ScannedCandidate> &candidates) {
  std::vector<CheatSourceDescriptor> result;
  result.reserve(candidates.size());
  for (const ScannedCandidate &candidate : candidates) {
    CheatSourceDescriptor descriptor;
    descriptor.path = std::string(ANIKETOS_CHEATS_DIR) + "/" + candidate.name;
    descriptor.source_id = candidate.parts.source_id;
    descriptor.process = candidate.parts.process;
    descriptor.extension_rank = candidate.parts.extension_rank;
    result.push_back(std::move(descriptor));
  }
  return result;
}

bool normalizeGame(const GameKey &game, std::string &title_id,
                   std::string &version) {
  if (game.title_id.empty() || game.version.empty() ||
      game.title_id.size() >= ANIKETOS_CHEAT_TITLE_ID_LEN ||
      game.version.size() >= ANIKETOS_CHEAT_VERSION_LEN ||
      game.version == "unknown") {
    return false;
  }
  char title[ANIKETOS_CHEAT_TITLE_ID_LEN];
  char normalized_version[ANIKETOS_CHEAT_VERSION_LEN];
  std::snprintf(title, sizeof(title), "%s", game.title_id.c_str());
  uppercaseAscii(title);
  aniketos_cheat_normalize_filename_token(game.version.c_str(),
                                          normalized_version,
                                          sizeof(normalized_version));
  title_id = title;
  version = normalized_version;
  return !title_id.empty() && !version.empty();
}

}

std::vector<CheatSourceDescriptor> CheatRepository::resolveBrowse(
    const GameKey &game) {
  std::string title_id;
  std::string version;
  if (!normalizeGame(game, title_id, version) ||
      !cheatDirectoryAvailable()) {
    return {};
  }
  return toDescriptors(scanMatchingPaths(title_id.c_str(), version, nullptr));
}

std::vector<CheatSourceDescriptor> CheatRepository::resolveRuntime(
    const GameKey &game, const ProcessIdentity &process_identity) {
  char process[ANIKETOS_CHEAT_PROCESS_LEN] = {};
  aniketos_cheat_normalize_filename_token(
      process_identity.process_name.c_str(), process, sizeof(process));
  std::string title_id;
  std::string version;
  if (!normalizeGame(game, title_id, version) || process[0] == '\0' ||
      !cheatDirectoryAvailable()) {
    return {};
  }
  return toDescriptors(
      scanMatchingPaths(title_id.c_str(), version, process));
}

bool CheatRepository::fileExists(const std::string &path) {
  return !path.empty() && if_exists(path.c_str());
}

bool CheatRepository::statSignature(const std::string &path,
                                    FileSignature &out) {
  struct stat st {};
  if (::stat(path.c_str(), &st) != 0) {
    return false;
  }
  fillSignature(out, path, st);
  return true;
}

int CheatRepository::loadFile(const std::string &path,
                              aniketos_cheat_file_t &out) {
  return CheatParserFactory::loadFile(path, out);
}

void CheatRepository::ensureCheatsDir() {
  ::mkdir(ANIKETOS_DATA_ROOT, 0777);
  ::mkdir(ANIKETOS_CHEATS_DIR, 0777);
}

int CheatRepository::flattenInstallTree(const std::string &root,
                                        aniketos_cheat_progress_fn progress,
                                        void *progress_user,
                                        aniketos_cheat_cancel_fn should_cancel,
                                        void *cancel_user) {
  return aniketos_cheat_flatten_install_tree_cancellable(
      root.c_str(), progress, progress_user, should_cancel, cancel_user);
}

}
