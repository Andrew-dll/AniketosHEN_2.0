#include "connect/files_tree.hpp"

#include <cerrno>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <sys/statvfs.h>
#include <sys/time.h>
#include <unistd.h>

namespace web::files_tree {
namespace {

namespace rules = web::files_rules;
using rules::from_errno;
using rules::join;
using rules::same_folder;

constexpr size_t kChunk = 1024 * 1024;
constexpr int kMaxDepth = 128;
constexpr unsigned kMaxParts = 100;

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

int statvfs_retry(const char *path, struct statvfs *st) {
  int result;
  do {
    result = statvfs(path, st);
  } while (result != 0 && errno == EINTR);
  return result;
}

int fsync_retry(int fd) {
  int result;
  do {
    result = fsync(fd);
  } while (result != 0 && errno == EINTR);
  return result;
}

DIR *opendir_retry(const char *path) {
  DIR *dir;
  do {
    dir = opendir(path);
  } while (!dir && errno == EINTR);
  return dir;
}

bool cancelled(const std::atomic<bool> *cancel) {
  return cancel && cancel->load();
}

bool cancelled(const Walk &walk) { return cancelled(walk.cancel); }

bool is_dot(const char *name) {
  return !std::strcmp(name, ".") || !std::strcmp(name, "..");
}

bool ends_with(std::string_view text, std::string_view suffix) {
  return text.size() >= suffix.size() &&
         text.compare(text.size() - suffix.size(), suffix.size(), suffix) == 0;
}

bool write_all(int fd, const uint8_t *data, size_t size) {
  size_t done = 0;
  while (done < size) {
    const ssize_t n = write(fd, data + done, size - done);
    if (n < 0) {
      if (errno == EINTR)
        continue;
      return false;
    }
    if (n == 0) {
      errno = EIO;
      return false;
    }
    done += static_cast<size_t>(n);
  }
  return true;
}

DIR *open_child(const std::string &path, const struct stat &st, Err *err) {
  if (!same_folder(path, &st)) {
    *err = Err::NotFound;
    return nullptr;
  }
  DIR *dir = opendir_retry(path.c_str());
  if (!dir)
    *err = from_errno(errno);
  return dir;
}

void measure_at(const std::string &path, dev_t dev, uint64_t *bytes, uint64_t *entries,
                uint64_t max, int depth, const std::atomic<bool> *cancel,
                bool skip_parts) {
  struct stat st {};
  if (*entries >= max || cancelled(cancel) || lstat_retry(path.c_str(), &st) != 0)
    return;
  if (skip_parts && ends_with(path, rules::kPart))
    return;
  ++*entries;
  if (S_ISREG(st.st_mode))
    *bytes += static_cast<uint64_t>(st.st_size);
  if (!S_ISDIR(st.st_mode) || st.st_dev != dev || depth >= kMaxDepth)
    return;
  Err e = Err::None;
  DIR *dir = open_child(path, st, &e);
  if (!dir)
    return;
  while (const dirent *entry = readdir(dir)) {
    if (!is_dot(entry->d_name)) {
      measure_at(join(path, entry->d_name), dev, bytes, entries, max, depth + 1, cancel,
                 skip_parts);
    }
  }
  closedir(dir);
}

Err copy_file(Walk &walk, const std::string &src, const struct stat &src_st,
              const std::string &dst_dir, const struct stat &dst_st,
              const std::string &name, bool rename, std::string *made) {
  Err e = room(dst_dir, static_cast<uint64_t>(src_st.st_size), walk.margin);
  if (e != Err::None)
    return e;
  const int in = open_retry(src.c_str(), O_RDONLY | O_NOFOLLOW | O_NONBLOCK, 0);
  if (in < 0)
    return from_errno(errno);
  struct stat now {};
  if (fstat_retry(in, &now) != 0) {
    const int saved = errno;
    close(in);
    return from_errno(saved);
  }
  if (!S_ISREG(now.st_mode) || now.st_ino != src_st.st_ino || now.st_dev != src_st.st_dev) {
    close(in);
    return Err::NotFound;
  }
  std::string part;
  int out = -1;
  struct stat part_st {};
  e = open_part(dst_dir, name, &part, &out, &part_st, &dst_st);
  if (e != Err::None) {
    close(in);
    return e;
  }
  if (walk.buf.empty())
    walk.buf.resize(kChunk);
  while (e == Err::None) {
    if (cancelled(walk)) {
      e = Err::Io;
      break;
    }
    const ssize_t n = read(in, walk.buf.data(), walk.buf.size());
    if (n < 0) {
      if (errno == EINTR)
        continue;
      e = from_errno(errno);
      break;
    }
    if (n == 0)
      break;
    if (!write_all(out, walk.buf.data(), static_cast<size_t>(n))) {
      e = from_errno(errno);
      break;
    }
    if (walk.progress)
      walk.progress(static_cast<uint64_t>(n));
  }
  close(in);
  if (e == Err::None && fsync_retry(out) != 0)
    e = from_errno(errno);
  const struct timeval times[2] = {{now.st_atime, 0}, {now.st_mtime, 0}};
  (void)futimes(out, times);
  close(out);
  if (e == Err::None)
    e = rules::commit_file(part, dst_dir, name, rename, made, &dst_st);
  if (e != Err::None)
    rules::drop(part, part_st);
  return e;
}

Err copy_at(Walk &walk, const std::string &src, const std::string &dst_dir,
            const struct stat &dst_st, const std::string &name, bool rename,
            std::string *made, int depth) {
  if (cancelled(walk))
    return Err::Io;
  if (walk.entries_left == 0)
    return Err::BadPath;
  --walk.entries_left;
  struct stat st {};
  if (lstat_retry(src.c_str(), &st) != 0)
    return from_errno(errno);
  if (walk.current)
    walk.current(name);
  if (S_ISREG(st.st_mode))
    return copy_file(walk, src, st, dst_dir, dst_st, name, rename, made);
  if (!S_ISDIR(st.st_mode) || st.st_dev != walk.dev ||
      walk.made.count({st.st_dev, st.st_ino}) != 0) {
    ++walk.skipped;
    return Err::None;
  }
  if (depth >= kMaxDepth)
    return Err::BadPath;
  Err e = Err::None;
  DIR *in = open_child(src, st, &e);
  if (!in)
    return e;
  e = rules::make_dir(dst_dir, name, rename, made, &dst_st);
  struct stat out_st {};
  if (e == Err::None && lstat_retry(made->c_str(), &out_st) != 0)
    e = from_errno(errno);
  if (e == Err::None) {
    walk.made.insert({out_st.st_dev, out_st.st_ino});
    while (e == Err::None) {
      errno = 0;
      const dirent *entry = readdir(in);
      if (!entry) {
        if (errno != 0)
          e = from_errno(errno);
        break;
      }
      if (is_dot(entry->d_name))
        continue;
      if (!same_folder(src, &st)) {
        e = Err::NotFound;
        break;
      }
      std::string child;
      e = copy_at(walk, join(src, entry->d_name), *made, out_st, entry->d_name, false,
                  &child, depth + 1);
    }
  }
  closedir(in);
  return e;
}

Err remove_at(Walk &walk, const std::string &dir, const struct stat &dir_st,
              const std::string &name, int depth) {
  if (cancelled(walk))
    return Err::Io;
  if (!same_folder(dir, &dir_st))
    return Err::NotFound;
  const std::string path = join(dir, name);
  struct stat st {};
  if (lstat_retry(path.c_str(), &st) != 0)
    return from_errno(errno);
  if (S_ISDIR(st.st_mode)) {
    if (st.st_dev != walk.dev)
      return Err::ReadOnly;
    if (depth >= kMaxDepth)
      return Err::BadPath;
    Err e = Err::None;
    DIR *entry_dir = open_child(path, st, &e);
    if (!entry_dir)
      return e;
    for (bool again = true; again && e == Err::None;) {
      again = false;
      rewinddir(entry_dir);
      while (e == Err::None) {
        errno = 0;
        const dirent *entry = readdir(entry_dir);
        if (!entry) {
          if (errno != 0)
            e = from_errno(errno);
          break;
        }
        if (is_dot(entry->d_name))
          continue;
        e = remove_at(walk, path, st, entry->d_name, depth + 1);
        again = true;
      }
    }
    closedir(entry_dir);
    if (e != Err::None)
      return e;
    if (!same_folder(dir, &dir_st))
      return Err::NotFound;
    if (rmdir(path.c_str()) != 0)
      return from_errno(errno);
  } else if (unlink(path.c_str()) != 0) {
    return from_errno(errno);
  }
  if (walk.count_removed && walk.progress)
    walk.progress(1);
  return Err::None;
}

}

Err open_file(const std::string &real, int *fd, struct stat *st) {
  struct stat first {};
  if (lstat_retry(real.c_str(), &first) != 0)
    return from_errno(errno);
  if (!S_ISREG(first.st_mode))
    return Err::BadPath;
  *fd = open_retry(real.c_str(), O_RDONLY | O_NONBLOCK | O_NOFOLLOW, 0);
  if (*fd < 0)
    return from_errno(errno);
  if (fstat_retry(*fd, st) != 0) {
    const int saved = errno;
    close(*fd);
    *fd = -1;
    return from_errno(saved);
  }
  if (!S_ISREG(st->st_mode) || st->st_ino != first.st_ino || st->st_dev != first.st_dev) {
    close(*fd);
    *fd = -1;
    return Err::BadPath;
  }
  return Err::None;
}

Err check_dir(const std::string &real, dev_t dev, struct stat *st) {
  if (lstat_retry(real.c_str(), st) != 0)
    return from_errno(errno);
  return S_ISDIR(st->st_mode) && st->st_dev == dev && same_folder(real, st) ? Err::None
                                                                            : Err::ReadOnly;
}

Err open_part(const std::string &dir, const std::string &name, std::string *part, int *fd,
              struct stat *st, const struct stat *was) {
  *fd = -1;
  for (unsigned n = 0; n < kMaxParts; ++n) {
    if (!same_folder(dir, was)) {
      part->clear();
      return Err::ReadOnly;
    }
    *part = join(dir, rules::part_name(name, n));
    *fd = open_retry(part->c_str(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW, 0644);
    if (*fd < 0) {
      const int open_error = errno;
      if (open_error == EEXIST)
        continue;
      part->clear();
      return from_errno(open_error);
    }
    struct stat now {};
    if (fstat_retry(*fd, st) != 0) {
      const int saved = errno;
      close(*fd);
      *fd = -1;
      part->clear();
      return from_errno(saved);
    }
    if (lstat_retry(part->c_str(), &now) != 0) {
      const int saved = errno;
      close(*fd);
      *fd = -1;
      rules::drop(*part, *st);
      part->clear();
      return from_errno(saved);
    }
    if (now.st_dev != st->st_dev || now.st_ino != st->st_ino) {
      close(*fd);
      *fd = -1;
      rules::drop(*part, *st);
      part->clear();
      return Err::NotFound;
    }
    if (!same_folder(dir, was)) {
      close(*fd);
      *fd = -1;
      rules::drop(*part, *st);
      part->clear();
      return Err::ReadOnly;
    }
    return Err::None;
  }
  part->clear();
  return Err::Exists;
}

Err room(const std::string &dir, uint64_t need, uint64_t margin) {
  struct statvfs sv {};
  if (statvfs_retry(dir.c_str(), &sv) != 0)
    return from_errno(errno);
  const uint64_t free_bytes =
      static_cast<uint64_t>(sv.f_bavail) * static_cast<uint64_t>(sv.f_frsize);
  return free_bytes >= margin && free_bytes - margin >= need ? Err::None : Err::NoSpace;
}

bool holds(const std::string &src_real, const std::string &dir_real) {
  struct stat src {};
  if (lstat_retry(src_real.c_str(), &src) != 0 || !S_ISDIR(src.st_mode))
    return false;
  for (std::string cur = dir_real; !cur.empty();) {
    struct stat st {};
    if (stat_retry(cur.c_str(), &st) == 0 && st.st_dev == src.st_dev && st.st_ino == src.st_ino)
      return true;
    const size_t slash = cur.find_last_of('/');
    if (cur == "/" || slash == std::string::npos)
      break;
    cur = slash == 0 ? "/" : cur.substr(0, slash);
  }
  return false;
}

void measure(const std::string &path, dev_t dev, uint64_t *bytes, uint64_t *entries,
             uint64_t max, const std::atomic<bool> *cancel, bool skip_parts) {
  measure_at(path, dev, bytes, entries, max, 0, cancel, skip_parts);
}

Err copy_tree(Walk &walk, const std::string &src, const std::string &dst_dir,
              const struct stat &dst_st, const std::string &name, bool rename,
              std::string *made) {
  return copy_at(walk, src, dst_dir, dst_st, name, rename, made, 0);
}

Err remove_tree(Walk &walk, const std::string &dir, const struct stat &dir_st,
                const std::string &name) {
  return remove_at(walk, dir, dir_st, name, 0);
}

}
