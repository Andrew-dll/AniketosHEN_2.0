#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <sys/stat.h>
#include <vector>

namespace web::files_rules {

constexpr size_t kMaxName = 255;
constexpr size_t kMaxPath = 1024;
constexpr const char *kPart = ".ak-part";

enum class Err { None, BadPath, BadName, Forbidden, ReadOnly, NotFound, Exists, NoSpace, Io };

const char *code(Err e);
int status(Err e);
const char *message(Err e);
Err from_errno(int e);
int last_io_errno();

struct Root {
  std::string id;
  std::string path;
  std::string real;
  std::string label;
  std::string kind;
  bool writable = false;
};

bool valid_name(std::string_view name);
bool new_name(std::string_view name);
bool drive_mount(std::string_view path);
bool inside(std::string_view path, std::string_view root);
bool split_parent(std::string_view path, std::string *dir, std::string *name);

Err resolve(const std::string &path, std::string *real);
Err resolve_entry(const std::string &path, std::string *real);
Err may_read(const std::string &real);
bool special_fs(std::string_view fstype);
const Root *writable_root(const std::string &real, const std::vector<Root> &roots);
Err may_write_in(const std::string &real, const std::vector<Root> &roots);
Err may_change(const std::string &real, const std::vector<Root> &roots);
std::string shown(const std::string &real, const std::vector<Root> &roots);
std::string root_id(const std::string &real, const std::vector<Root> &roots);

std::string numbered(std::string_view name, unsigned n, bool folder = false);
std::string part_name(std::string_view name, unsigned n = 0);
std::string join(const std::string &dir, const std::string &name);
bool same_folder(const std::string &dir, const struct stat *was);
void drop(const std::string &path, const struct stat &st);

Err free_name(const std::string &dir, const std::string &name, bool rename, std::string *out,
              const struct stat *was = nullptr);

Err commit_file(const std::string &part, const std::string &dir, const std::string &name,
                bool rename, std::string *final_path, const struct stat *was = nullptr);
Err replace_file(const std::string &part, const std::string &dir, const std::string &name,
                 const struct stat &old, const struct stat *was = nullptr);
Err make_dir(const std::string &dir, const std::string &name, bool rename,
             std::string *final_path, const struct stat *was = nullptr);
Err move_entry(const std::string &from, const std::string &dir, const std::string &name,
               bool rename, std::string *final_path, const struct stat *was = nullptr);

struct Filter {
  std::string q;
  int type = 0;
  int64_t min_size = -1;
  int64_t max_size = -1;
  std::vector<std::string> ext;
};

std::vector<std::string> parse_ext(std::string_view list);
bool matches(const Filter &f, std::string_view name, bool dir, int64_t size);

bool utf8_text(std::string_view bytes, bool cut);

}
