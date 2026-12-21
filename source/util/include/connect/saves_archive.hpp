#pragma once

#include "remote_saves.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace web::saves {

using Progress = void (*)(uint64_t done, void *user);

bool write_zip(const std::string &zip_path, const std::string &dir, const std::string &title,
               const std::vector<std::string> &names, const std::string &manifest,
               Progress progress, void *user, std::string *error);

bool check_zip(const std::string &zip_path, const std::string &title, bool ps4_target,
               remote_saves::Plan *plan, std::string *manifest, std::string *error);

bool extract_zip(const std::string &zip_path, const std::string &title, bool ps4_target,
                 const std::string &dest_dir, Progress progress, void *user,
                 std::vector<std::string> *names, std::string *error);

}
