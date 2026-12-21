#pragma once

#include "connect/files_rules.hpp"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <set>
#include <string>
#include <sys/stat.h>
#include <sys/types.h>
#include <utility>
#include <vector>

namespace web::files_tree {

using files_rules::Err;

Err open_file(const std::string &real, int *fd, struct stat *st);
Err check_dir(const std::string &real, dev_t dev, struct stat *st);
Err open_part(const std::string &dir, const std::string &name, std::string *part, int *fd,
              struct stat *st, const struct stat *was = nullptr);
Err room(const std::string &dir, uint64_t need, uint64_t margin);
bool holds(const std::string &src_real, const std::string &dir_real);

struct Walk {
  const std::atomic<bool> *cancel = nullptr;
  std::function<void(uint64_t)> progress;
  std::function<void(const std::string &)> current;
  dev_t dev = 0;
  uint64_t margin = 0;
  uint64_t entries_left = UINT64_MAX;
  bool count_removed = false;
  size_t skipped = 0;
  std::set<std::pair<dev_t, ino_t>> made;
  std::vector<uint8_t> buf;
};

void measure(const std::string &path, dev_t dev, uint64_t *bytes, uint64_t *entries,
             uint64_t max, const std::atomic<bool> *cancel = nullptr,
             bool skip_parts = false);
Err copy_tree(Walk &w, const std::string &src, const std::string &dst_dir,
              const struct stat &dst_st, const std::string &name, bool rename,
              std::string *made);
Err remove_tree(Walk &w, const std::string &dir, const struct stat &dir_st,
                const std::string &name);

}
