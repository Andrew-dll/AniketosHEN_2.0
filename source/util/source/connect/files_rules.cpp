#include "connect/files_rules.hpp"

#include <atomic>
#include <cerrno>
#include <climits>
#include <cstdlib>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace web::files_rules {
namespace {

constexpr unsigned kMaxNumber = 9999;

int lstat_retry(const char *path, struct stat *st) {
  int result;
  do {
    result = lstat(path, st);
  } while (result != 0 && errno == EINTR);
  return result;
}

int stat_retry(const char *path, struct stat *st) {
  int result;
  do {
    result = stat(path, st);
  } while (result != 0 && errno == EINTR);
  return result;
}

int fstat_retry(int fd, struct stat *st) {
  int result;
  do {
    result = fstat(fd, st);
  } while (result != 0 && errno == EINTR);
  return result;
}

int open_retry(const char *path, int flags, mode_t mode) {
  int fd;
  do {
    fd = open(path, flags, mode);
  } while (fd < 0 && errno == EINTR);
  return fd;
}

int mkdir_retry(const char *path, mode_t mode) {
  int result;
  do {
    result = mkdir(path, mode);
  } while (result != 0 && errno == EINTR);
  return result;
}

char *realpath_retry(const char *path, char *resolved) {
  char *result;
  do {
    result = realpath(path, resolved);
  } while (!result && errno == EINTR);
  return result;
}

std::atomic<int> last_unexpected_errno{0};

bool ends_with(std::string_view text, std::string_view suffix) {
  return text.size() >= suffix.size() &&
         text.compare(text.size() - suffix.size(), suffix.size(), suffix) == 0;
}

bool same_device(const std::string &real, const Root &root, bool entry) {
  struct stat a {}, b {};
  const int got = entry ? lstat_retry(real.c_str(), &a) : stat_retry(real.c_str(), &a);
  return got == 0 && stat_retry(root.real.c_str(), &b) == 0 && a.st_dev == b.st_dev;
}

std::string cut_utf8(std::string_view text, size_t max) {
  if (text.size() <= max)
    return std::string(text);
  size_t end = max;
  while (end > 0 && (static_cast<unsigned char>(text[end]) & 0xC0) == 0x80)
    --end;
  return std::string(text.substr(0, end));
}

Err candidate(const std::string &name, bool rename, unsigned *n, std::string *out,
              bool folder = false) {
  if (*n > 1 && !rename)
    return Err::Exists;
  if (*n > kMaxNumber)
    return Err::Exists;
  *out = *n == 1 ? name : numbered(name, *n, folder);
  ++*n;
  return Err::None;
}

const Root *matching_root(const std::string &real, const std::vector<Root> &roots,
                          bool writable_only) {
  const Root *best = nullptr;
  for (const Root &root : roots) {
    if (root.real.empty() || (writable_only && (!root.writable || root.real == "/")))
      continue;
    if (!inside(real, root.real))
      continue;
    if (!best || root.real.size() > best->real.size())
      best = &root;
  }
  return best;
}

void drop_directory(const std::string &path, const struct stat &st) {
  struct stat now {};
  if (lstat_retry(path.c_str(), &now) == 0 && now.st_dev == st.st_dev && now.st_ino == st.st_ino)
    (void)rmdir(path.c_str());
}

}

std::string join(const std::string &dir, const std::string &name) {
  return dir == "/" ? "/" + name : dir + "/" + name;
}

bool same_folder(const std::string &dir, const struct stat *was) {
  if (!was)
    return true;
  char resolved[PATH_MAX];
  struct stat now {};
  return realpath_retry(dir.c_str(), resolved) && dir == resolved &&
         lstat_retry(dir.c_str(), &now) == 0 && S_ISDIR(now.st_mode) &&
         now.st_dev == was->st_dev && now.st_ino == was->st_ino;
}

void drop(const std::string &path, const struct stat &st) {
  struct stat now {};
  if (lstat_retry(path.c_str(), &now) == 0 && now.st_dev == st.st_dev && now.st_ino == st.st_ino)
    (void)unlink(path.c_str());
}

const char *code(Err e) {
  switch (e) {
  case Err::None:
    return "";
  case Err::BadPath:
    return "bad_path";
  case Err::BadName:
    return "bad_name";
  case Err::Forbidden:
    return "forbidden";
  case Err::ReadOnly:
    return "read_only";
  case Err::NotFound:
    return "not_found";
  case Err::Exists:
    return "exists";
  case Err::NoSpace:
    return "no_space";
  case Err::Io:
    return "io";
  }
  return "io";
}

int status(Err e) {
  switch (e) {
  case Err::None:
    return 200;
  case Err::BadPath:
  case Err::BadName:
    return 400;
  case Err::Forbidden:
  case Err::ReadOnly:
    return 403;
  case Err::NotFound:
    return 404;
  case Err::Exists:
    return 409;
  case Err::NoSpace:
    return 507;
  case Err::Io:
    return 500;
  }
  return 500;
}

const char *message(Err e) {
  switch (e) {
  case Err::None:
    return "";
  case Err::BadPath:
    return "That path is not valid here.";
  case Err::BadName:
    return "That name is not valid.";
  case Err::Forbidden:
    return "This place cannot be opened.";
  case Err::ReadOnly:
    return "This place is read-only; only /data and USB or extended drives are written.";
  case Err::NotFound:
    return "Not found; reload the folder.";
  case Err::Exists:
    return "Something with this name is already there.";
  case Err::NoSpace:
    return "Not enough free space.";
  case Err::Io:
    return "The console could not do it.";
  }
  return "";
}

int last_io_errno() { return last_unexpected_errno.load(); }

Err from_errno(int e) {
  switch (e) {
  case ENOENT:
  case ENOTDIR:
    return Err::NotFound;
  case EEXIST:
  case ENOTEMPTY:
    return Err::Exists;
  case ENOSPC:
  case EDQUOT:
    return Err::NoSpace;
  case EROFS:
    return Err::ReadOnly;
  case ENAMETOOLONG:
    return Err::BadName;
  default:
    last_unexpected_errno.store(e);
    return Err::Io;
  }
}

bool valid_name(std::string_view name) {
  return !name.empty() && name.size() <= kMaxName && name != "." && name != ".." &&
         name.find('/') == std::string_view::npos &&
         name.find('\0') == std::string_view::npos;
}

bool new_name(std::string_view name) {
  return valid_name(name) && !ends_with(name, kPart);
}

bool drive_mount(std::string_view path) {
  if (path.size() < 9 || path.compare(0, 5, "/mnt/") != 0)
    return false;
  const std::string_view kind = path.substr(5, 3);
  if (kind != "usb" && kind != "ext")
    return false;
  for (const char c : path.substr(8)) {
    if (c < '0' || c > '9')
      return false;
  }
  return true;
}

bool inside(std::string_view path, std::string_view root) {
  if (root == "/")
    return !path.empty() && path.front() == '/';
  return path.compare(0, root.size(), root) == 0 &&
         (path.size() == root.size() || path[root.size()] == '/');
}

bool split_parent(std::string_view path, std::string *dir, std::string *name) {
  while (path.size() > 1 && path.back() == '/')
    path.remove_suffix(1);
  if (path.size() < 2 || path.front() != '/')
    return false;
  const size_t slash = path.find_last_of('/');
  *name = std::string(path.substr(slash + 1));
  *dir = slash == 0 ? "/" : std::string(path.substr(0, slash));
  return !name->empty();
}

Err resolve(const std::string &path, std::string *real) {
  if (path.empty() || path.front() != '/' || path.size() > kMaxPath ||
      path.find('\0') != std::string::npos)
    return Err::BadPath;
  char resolved[PATH_MAX];
  if (!realpath_retry(path.c_str(), resolved))
    return errno == ENOENT || errno == ENOTDIR ? Err::NotFound : Err::BadPath;
  *real = resolved;
  return real->size() > kMaxPath ? Err::BadPath : Err::None;
}

Err resolve_entry(const std::string &path, std::string *real) {
  std::string dir, name, parent;
  if (path.size() > kMaxPath || path.find('\0') != std::string::npos ||
      !split_parent(path, &dir, &name))
    return Err::BadPath;
  if (!valid_name(name))
    return Err::BadName;
  if (const Err e = resolve(dir, &parent); e != Err::None)
    return e;
  *real = join(parent, name);
  if (real->size() > kMaxPath)
    return Err::BadPath;
  struct stat st {};
  if (lstat_retry(real->c_str(), &st) != 0)
    return from_errno(errno);
  return Err::None;
}

Err may_read(const std::string &real) {
  return inside(real, "/dev") || inside(real, "/proc") ? Err::Forbidden : Err::None;
}

bool special_fs(std::string_view fstype) {
  return fstype == "devfs" || fstype == "fdescfs" || fstype == "procfs" ||
         fstype == "linprocfs" || fstype == "linsysfs";
}

const Root *writable_root(const std::string &real, const std::vector<Root> &roots) {
  return matching_root(real, roots, true);
}

Err may_write_in(const std::string &real, const std::vector<Root> &roots) {
  if (may_read(real) != Err::None)
    return Err::Forbidden;
  const Root *root = writable_root(real, roots);
  return root && same_device(real, *root, false) ? Err::None : Err::ReadOnly;
}

Err may_change(const std::string &real, const std::vector<Root> &roots) {
  if (may_read(real) != Err::None)
    return Err::Forbidden;
  const Root *root = writable_root(real, roots);
  return root && real != root->real && same_device(real, *root, true) ? Err::None
                                                                       : Err::ReadOnly;
}

std::string shown(const std::string &real, const std::vector<Root> &roots) {
  const Root *best = matching_root(real, roots, false);
  if (!best || best->real == "/")
    return real;
  return best->path + real.substr(best->real.size());
}

std::string root_id(const std::string &real, const std::vector<Root> &roots) {
  const Root *best = matching_root(real, roots, false);
  return best ? best->id : std::string();
}

std::string numbered(std::string_view name, unsigned n, bool folder) {
  const size_t dot = name.find_last_of('.');
  const std::string tag = " (" + std::to_string(n) + ")";
  const bool has_ext = !folder && dot != std::string_view::npos && dot > 0 &&
                       name.size() - dot + tag.size() < kMaxName;
  const std::string_view ext = has_ext ? name.substr(dot) : std::string_view();
  const size_t room = kMaxName - tag.size() - ext.size();
  return cut_utf8(has_ext ? name.substr(0, dot) : name, room) + tag + std::string(ext);
}

std::string part_name(std::string_view name, unsigned n) {
  const std::string tail = (n ? "." + std::to_string(n) : std::string()) + kPart;
  return cut_utf8(name, kMaxName - tail.size()) + tail;
}

Err free_name(const std::string &dir, const std::string &name, bool rename,
              std::string *out, const struct stat *was) {
  if (!same_folder(dir, was))
    return Err::ReadOnly;
  unsigned n = 1;
  std::string next;
  while (candidate(name, rename, &n, &next) == Err::None) {
    struct stat st {};
    if (lstat_retry(join(dir, next).c_str(), &st) != 0) {
      if (errno != ENOENT)
        return from_errno(errno);
      *out = next;
      return Err::None;
    }
  }
  return Err::Exists;
}

Err commit_file(const std::string &part, const std::string &dir, const std::string &name,
                bool rename, std::string *final_path, const struct stat *was) {
  unsigned n = 1;
  std::string next;
  while (candidate(name, rename, &n, &next) == Err::None) {
    if (!same_folder(dir, was))
      return Err::ReadOnly;
    const std::string target = join(dir, next);
    const int fd = open_retry(target.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW, 0644);
    if (fd < 0) {
      if (errno == EEXIST)
        continue;
      return from_errno(errno);
    }
    struct stat placeholder {};
    const bool known = fstat_retry(fd, &placeholder) == 0;
    const int stat_error = errno;
    close(fd);
    if (!known)
      return from_errno(stat_error);
    if (!same_folder(dir, was)) {
      drop(target, placeholder);
      return Err::ReadOnly;
    }
    if (::rename(part.c_str(), target.c_str()) != 0) {
      const int e = errno;
      drop(target, placeholder);
      return same_folder(dir, was) ? from_errno(e) : Err::ReadOnly;
    }
    *final_path = target;
    return Err::None;
  }
  return Err::Exists;
}

Err replace_file(const std::string &part, const std::string &dir, const std::string &name,
                 const struct stat &old, const struct stat *was) {
  if (!same_folder(dir, was))
    return Err::ReadOnly;
  const std::string target = join(dir, name);
  struct stat now {};
  if (lstat_retry(target.c_str(), &now) != 0)
    return from_errno(errno);
  if (!S_ISREG(now.st_mode) || now.st_dev != old.st_dev || now.st_ino != old.st_ino ||
      now.st_size != old.st_size || now.st_mtime != old.st_mtime)
    return Err::Exists;
  if (!same_folder(dir, was))
    return Err::ReadOnly;
  return ::rename(part.c_str(), target.c_str()) == 0 ? Err::None : from_errno(errno);
}

Err make_dir(const std::string &dir, const std::string &name, bool rename,
             std::string *final_path, const struct stat *was) {
  unsigned n = 1;
  std::string next;
  while (candidate(name, rename, &n, &next, true) == Err::None) {
    if (!same_folder(dir, was))
      return Err::ReadOnly;
    const std::string target = join(dir, next);
    if (mkdir_retry(target.c_str(), 0777) == 0) {
      struct stat made {};
      if (lstat_retry(target.c_str(), &made) != 0)
        return from_errno(errno);
      if (!same_folder(dir, was)) {
        drop_directory(target, made);
        return Err::ReadOnly;
      }
      *final_path = target;
      return Err::None;
    }
    if (errno != EEXIST)
      return from_errno(errno);
  }
  return Err::Exists;
}

Err move_entry(const std::string &from, const std::string &dir, const std::string &name,
               bool rename, std::string *final_path, const struct stat *was) {
  struct stat st {};
  if (lstat_retry(from.c_str(), &st) != 0)
    return from_errno(errno);
  if (!S_ISDIR(st.st_mode))
    return commit_file(from, dir, name, rename, final_path, was);
  unsigned n = 1;
  std::string next;
  while (candidate(name, rename, &n, &next, true) == Err::None) {
    if (!same_folder(dir, was))
      return Err::ReadOnly;
    const std::string target = join(dir, next);
    if (mkdir_retry(target.c_str(), 0777) != 0) {
      if (errno == EEXIST)
        continue;
      return from_errno(errno);
    }
    struct stat placeholder {};
    if (lstat_retry(target.c_str(), &placeholder) != 0) {
      const int e = errno;
      return same_folder(dir, was) ? from_errno(e) : Err::ReadOnly;
    }
    if (!same_folder(dir, was)) {
      drop_directory(target, placeholder);
      return Err::ReadOnly;
    }
    if (::rename(from.c_str(), target.c_str()) != 0) {
      const int e = errno;
      drop_directory(target, placeholder);
      return same_folder(dir, was) ? from_errno(e) : Err::ReadOnly;
    }
    *final_path = target;
    return Err::None;
  }
  return Err::Exists;
}

std::vector<std::string> parse_ext(std::string_view list) {
  std::vector<std::string> out;
  while (!list.empty()) {
    const size_t comma = list.find(',');
    std::string_view one = list.substr(0, comma);
    list = comma == std::string_view::npos ? std::string_view() : list.substr(comma + 1);
    while (!one.empty() && (one.front() == '.' || one.front() == ' '))
      one.remove_prefix(1);
    while (!one.empty() && one.back() == ' ')
      one.remove_suffix(1);
    if (one.empty())
      continue;
    std::string ext(one);
    for (char &c : ext) {
      if (c >= 'A' && c <= 'Z')
        c = static_cast<char>(c - 'A' + 'a');
    }
    out.push_back(ext);
  }
  return out;
}

bool matches(const Filter &f, std::string_view name, bool dir, int64_t size) {
  if ((f.type == 1 && dir) || (f.type == 2 && !dir))
    return false;
  const bool file_filter = f.min_size >= 0 || f.max_size >= 0 || !f.ext.empty();
  if (file_filter && dir)
    return false;
  if ((f.min_size >= 0 && size < f.min_size) || (f.max_size >= 0 && size > f.max_size))
    return false;
  std::string lower(name);
  for (char &c : lower) {
    if (c >= 'A' && c <= 'Z')
      c = static_cast<char>(c - 'A' + 'a');
  }
  if (!f.ext.empty()) {
    const size_t dot = lower.find_last_of('.');
    if (dot == std::string::npos || dot == 0)
      return false;
    bool any = false;
    for (const std::string &ext : f.ext) {
      if (lower.size() > ext.size() + 1 &&
          lower.compare(lower.size() - ext.size(), ext.size(), ext) == 0 &&
          lower[lower.size() - ext.size() - 1] == '.') {
        any = true;
        break;
      }
    }
    if (!any)
      return false;
  }
  return f.q.empty() || lower.find(f.q) != std::string::npos;
}

bool utf8_text(std::string_view bytes, bool cut) {
  for (size_t i = 0; i < bytes.size();) {
    const unsigned char c = static_cast<unsigned char>(bytes[i]);
    if (c == 0)
      return false;
    size_t len = 1;
    if (c >= 0x80) {
      if ((c >> 5) == 0x6)
        len = 2;
      else if ((c >> 4) == 0xE)
        len = 3;
      else if ((c >> 3) == 0x1E)
        len = 4;
      else
        return false;
    }
    if ((len == 2 && c < 0xC2) || (len == 4 && c > 0xF4))
      return false;
    if (i + len > bytes.size()) {
      for (size_t k = 1; i + k < bytes.size(); ++k) {
        if ((static_cast<unsigned char>(bytes[i + k]) & 0xC0) != 0x80)
          return false;
      }
      return cut;
    }
    if (len == 3) {
      const unsigned char next = static_cast<unsigned char>(bytes[i + 1]);
      if ((c == 0xE0 && next < 0xA0) || (c == 0xED && next >= 0xA0))
        return false;
    } else if (len == 4) {
      const unsigned char next = static_cast<unsigned char>(bytes[i + 1]);
      if ((c == 0xF0 && next < 0x90) || (c == 0xF4 && next > 0x8F))
        return false;
    }
    for (size_t k = 1; k < len; ++k) {
      if ((static_cast<unsigned char>(bytes[i + k]) & 0xC0) != 0x80)
        return false;
    }
    i += len;
  }
  return true;
}

}
