#include "x5guard/dumper.hpp"

#include <aniketos/distribution.h>
#include <aniketos/fs.h>
#include <cerrno>
#include <cstring>
#include <dirent.h>
#include <string>
#include <sys/stat.h>

namespace X5Guard::Dumper {
namespace {

constexpr const char *kRoot = ANIKETOS_DIST_USER_DATA_ROOT "/dumps/rnps";
constexpr int kMaxDepth = 3;
constexpr int kMaxEntries = 4096;

bool accumulate_directory(const std::string &dir, int depth,
                          unsigned long long *bytes, int *files,
                          int *entries) {
  DIR *handle = opendir(dir.c_str());
  if (!handle)
    return false;
  while (const struct dirent *entry = readdir(handle)) {
    if (std::strcmp(entry->d_name, ".") == 0 ||
        std::strcmp(entry->d_name, "..") == 0)
      continue;
    if (++*entries > kMaxEntries)
      break;
    const std::string path = dir + "/" + entry->d_name;
    struct stat info {};
    if (lstat(path.c_str(), &info) != 0)
      continue;
    if (S_ISDIR(info.st_mode)) {
      if (depth < kMaxDepth)
        (void)accumulate_directory(path, depth + 1, bytes, files, entries);
    } else if (S_ISREG(info.st_mode)) {
      *bytes += static_cast<unsigned long long>(info.st_size);
      ++*files;
    }
  }
  closedir(handle);
  return true;
}

}

bool FolderUsage(unsigned long long *bytes, int *files) {
  *bytes = 0;
  *files = 0;
  int entries = 0;
  if (!accumulate_directory(kRoot, 1, bytes, files, &entries)) {
    const int error = errno;
    if (error == ENOENT)
      return true;
    return false;
  }
  return true;
}

bool DeleteAll() {
  if (if_exists(kRoot))
    (void)rmtree(kRoot);
  const bool ok = !if_exists(kRoot);
  if (ok)
    ForgetSaved();
  return ok;
}

}
