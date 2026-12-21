#pragma once

#include "connect/files_tree.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace web::files_zip {

using files_rules::Err;

constexpr size_t kMaxEntries = 100000;

struct Item {
  std::string name;
  uint64_t size = 0;
  bool dir = false;
  bool link = false;
  bool encrypted = false;
  bool supported = true;
};

struct Plan {
  std::vector<std::string> paths;
  uint64_t bytes = 0;
  size_t skipped = 0;
  std::string error;
};

bool entry_path(std::string_view name, std::string *out);
Plan plan(const std::vector<Item> &items);

Err plan_file(const std::string &real, Plan *plan);

Err zip_tree(files_tree::Walk &w, const std::vector<std::string> &srcs,
             const std::string &dir, const struct stat &dir_st, const std::string &name,
             bool rename, std::string *made, std::string *why);

Err unzip_tree(files_tree::Walk &w, const std::string &real, const std::string &dir,
               const struct stat &dir_st, const std::string &name, bool rename,
               std::string *made, std::string *why);

}
