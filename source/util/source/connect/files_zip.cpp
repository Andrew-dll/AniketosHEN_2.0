#include "connect/files_zip.hpp"

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#include <miniz.h>
#pragma GCC diagnostic pop

#include <cerrno>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <set>
#include <unistd.h>

namespace web::files_zip {
namespace {

namespace rules = web::files_rules;
namespace tree = web::files_tree;
using rules::from_errno;
using rules::join;
using rules::same_folder;

constexpr int kMaxDepth = 128;

int lstat_retry(const char *path, struct stat *st) {
  int result;
  do {
    result = lstat(path, st);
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

int fsync_retry(int fd) {
  int result;
  do {
    result = fsync(fd);
  } while (result != 0 && errno == EINTR);
  return result;
}

int mkdir_retry(const char *path, mode_t mode) {
  int result;
  do {
    result = mkdir(path, mode);
  } while (result != 0 && errno == EINTR);
  return result;
}

bool cancelled(const tree::Walk &walk) { return walk.cancel && walk.cancel->load(); }

bool is_dot(const char *name) {
  return !std::strcmp(name, ".") || !std::strcmp(name, "..");
}

bool ends_with(std::string_view text, std::string_view suffix) {
  return text.size() >= suffix.size() &&
         text.compare(text.size() - suffix.size(), suffix.size(), suffix) == 0;
}

std::string base_name(const std::string &path) {
  const size_t slash = path.find_last_of('/');
  return slash == std::string::npos ? path : path.substr(slash + 1);
}

bool packed(const std::string &name) {
  static const char *kExt[] = {".zip", ".7z", ".rar", ".gz", ".xz", ".zst", ".bz2", ".pkg",
                               ".mp4", ".mkv", ".webm", ".mov", ".jpg", ".jpeg", ".png",
                               ".webp", ".mp3", ".m4a", ".ogg", ".flac"};
  std::string lower = name;
  for (char &c : lower) {
    if (c >= 'A' && c <= 'Z')
      c = static_cast<char>(c - 'A' + 'a');
  }
  for (const char *ext : kExt) {
    if (ends_with(lower, ext))
      return true;
  }
  return false;
}

struct IoState {
  int fd = -1;
  int error = 0;
  bool stopped = false;
  uint64_t limit = UINT64_MAX;
  tree::Walk *walk = nullptr;
};

size_t write_at(void *opaque, mz_uint64 offset, const void *data, size_t size) {
  IoState *io = static_cast<IoState *>(opaque);
  for (size_t done = 0; done < size;) {
    const ssize_t n = pwrite(io->fd, static_cast<const char *>(data) + done, size - done,
                             static_cast<off_t>(offset + done));
    if (n < 0 && errno == EINTR)
      continue;
    if (n <= 0) {
      io->error = n == 0 ? EIO : errno;
      return 0;
    }
    done += static_cast<size_t>(n);
  }
  return size;
}

size_t read_at(void *opaque, mz_uint64 offset, void *data, size_t size) {
  IoState *io = static_cast<IoState *>(opaque);
  size_t done = 0;
  while (done < size) {
    const ssize_t n = pread(io->fd, static_cast<char *>(data) + done, size - done,
                            static_cast<off_t>(offset + done));
    if (n < 0 && errno == EINTR)
      continue;
    if (n < 0) {
      io->error = errno;
      break;
    }
    if (n == 0)
      break;
    done += static_cast<size_t>(n);
  }
  return done;
}

size_t pull(void *opaque, mz_uint64 offset, void *buffer, size_t size) {
  IoState *io = static_cast<IoState *>(opaque);
  if (cancelled(*io->walk)) {
    io->stopped = true;
    return 0;
  }
  const size_t count = read_at(opaque, offset, buffer, size);
  if (count != 0 && io->walk->progress)
    io->walk->progress(count);
  return count;
}

size_t drain(void *opaque, mz_uint64 offset, const void *buffer, size_t size) {
  IoState *io = static_cast<IoState *>(opaque);
  if (cancelled(*io->walk)) {
    io->stopped = true;
    return 0;
  }
  if (offset > io->limit || size > io->limit - offset) {
    io->error = EFBIG;
    return 0;
  }
  if (write_at(opaque, offset, buffer, size) != size)
    return 0;
  if (io->walk->progress)
    io->walk->progress(size);
  return size;
}

Err zip_err(const IoState &io) { return io.error != 0 ? from_errno(io.error) : Err::Io; }

struct Writer {
  mz_zip_archive zip {};
  IoState out;
  tree::Walk &walk;
  size_t entries = 0;
};

Err add(Writer &writer, const std::string &path, const std::string &entry, int depth) {
  tree::Walk &walk = writer.walk;
  if (cancelled(walk))
    return Err::Io;
  if (++writer.entries > kMaxEntries)
    return Err::BadPath;
  struct stat st {};
  if (lstat_retry(path.c_str(), &st) != 0)
    return from_errno(errno);
  if (S_ISREG(st.st_mode)) {
    if (ends_with(path, rules::kPart))
      return Err::None;
    IoState in;
    in.walk = &walk;
    struct stat now {};
    Err e = tree::open_file(path, &in.fd, &now);
    if (e != Err::None)
      return e;
    if (walk.current)
      walk.current(base_name(path));
#ifndef MINIZ_NO_TIME
    const MZ_TIME_T mtime = now.st_mtime;
    const MZ_TIME_T *when = &mtime;
#else
    const MZ_TIME_T *when = nullptr;
#endif
    const bool ok = mz_zip_writer_add_read_buf_callback(
        &writer.zip, entry.c_str(), pull, &in, static_cast<mz_uint64>(now.st_size), when,
        nullptr, 0, packed(entry) ? MZ_NO_COMPRESSION : MZ_BEST_SPEED, nullptr, 0, nullptr, 0);
    close(in.fd);
    if (in.stopped)
      return Err::Io;
    if (in.error != 0)
      return from_errno(in.error);
    return ok ? Err::None : zip_err(writer.out);
  }
  if (!S_ISDIR(st.st_mode) || st.st_dev != walk.dev) {
    ++walk.skipped;
    return Err::None;
  }
  if (depth >= kMaxDepth)
    return Err::BadPath;
  if (!mz_zip_writer_add_mem(&writer.zip, (entry + "/").c_str(), nullptr, 0,
                             MZ_NO_COMPRESSION))
    return zip_err(writer.out);
  if (!same_folder(path, &st))
    return Err::NotFound;
  DIR *dir = opendir(path.c_str());
  if (!dir)
    return from_errno(errno);
  Err e = Err::None;
  while (e == Err::None) {
    errno = 0;
    const dirent *child = readdir(dir);
    if (!child) {
      if (errno != 0)
        e = from_errno(errno);
      break;
    }
    if (is_dot(child->d_name))
      continue;
    if (!same_folder(path, &st)) {
      e = Err::NotFound;
      break;
    }
    e = add(writer, join(path, child->d_name), entry + "/" + child->d_name, depth + 1);
  }
  closedir(dir);
  return e;
}

struct Reader {
  mz_zip_archive zip {};
  IoState in;
  bool initialized = false;
  ~Reader() {
    if (initialized)
      mz_zip_reader_end(&zip);
    if (in.fd >= 0)
      close(in.fd);
  }
};

Err open_zip(const std::string &real, Reader &reader, Plan *out) {
  struct stat st {};
  Err e = tree::open_file(real, &reader.in.fd, &st);
  if (e != Err::None)
    return e;
  reader.zip.m_pRead = read_at;
  reader.zip.m_pIO_opaque = &reader.in;
  if (!mz_zip_reader_init(&reader.zip, static_cast<mz_uint64>(st.st_size), 0)) {
    if (reader.in.error != 0)
      return from_errno(reader.in.error);
    out->error = "This is not a zip file, or it is damaged.";
    return Err::BadPath;
  }
  reader.initialized = true;
  const mz_uint count = mz_zip_reader_get_num_files(&reader.zip);
  if (static_cast<size_t>(count) > kMaxEntries) {
    out->error = "The zip has too many entries.";
    return Err::BadPath;
  }
  std::vector<Item> items;
  items.reserve(count);
  for (mz_uint i = 0; i < count; ++i) {
    mz_zip_archive_file_stat info {};
    if (!mz_zip_reader_file_stat(&reader.zip, i, &info)) {
      if (reader.in.error != 0)
        return from_errno(reader.in.error);
      out->error = "The zip's file list is damaged.";
      return Err::BadPath;
    }
    Item item;
    item.name = info.m_filename;
    item.size = info.m_uncomp_size;
    item.dir = info.m_is_directory;
    item.link = (static_cast<mode_t>(info.m_external_attr >> 16) & S_IFMT) == S_IFLNK;
    item.encrypted = info.m_is_encrypted;
    item.supported = info.m_is_supported;
    items.push_back(std::move(item));
  }
  *out = plan(items);
  return out->error.empty() ? Err::None : Err::BadPath;
}

Err place(tree::Walk &walk, Reader &reader, mz_uint index, const std::string &top,
          const struct stat &top_st, const std::string &rel, bool is_dir,
          std::string *why) {
  std::string cur = top;
  struct stat cur_st = top_st;
  size_t start = 0;
  for (;;) {
    const size_t slash = rel.find('/', start);
    const std::string part =
        rel.substr(start, slash == std::string::npos ? std::string::npos : slash - start);
    const bool last = slash == std::string::npos;
    if (!same_folder(cur, &cur_st))
      return Err::ReadOnly;
    const std::string next = join(cur, part);
    if (last && !is_dir) {
      IoState out;
      out.walk = &walk;
      mz_zip_archive_file_stat info {};
      if (!mz_zip_reader_file_stat(&reader.zip, index, &info)) {
        *why = "bad_zip";
        return Err::BadPath;
      }
      out.limit = info.m_uncomp_size;
      out.fd = open_retry(next.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW, 0644);
      if (out.fd < 0)
        return from_errno(errno);
      if (walk.current)
        walk.current(part);
      const bool ok =
          mz_zip_reader_extract_to_callback(&reader.zip, index, drain, &out, 0);
      close(out.fd);
      if (out.stopped)
        return Err::Io;
      if (out.error != 0) {
        if (out.error == EFBIG) {
          *why = "bad_zip";
          return Err::BadPath;
        }
        return from_errno(out.error);
      }
      if (reader.in.error != 0)
        return from_errno(reader.in.error);
      if (!ok) {
        *why = "bad_zip";
        return Err::BadPath;
      }
      return Err::None;
    }
    if (mkdir_retry(next.c_str(), 0777) != 0 && errno != EEXIST)
      return from_errno(errno);
    struct stat st {};
    if (lstat_retry(next.c_str(), &st) != 0)
      return from_errno(errno);
    if (!S_ISDIR(st.st_mode) || st.st_dev != top_st.st_dev)
      return Err::Exists;
    if (last)
      return Err::None;
    cur = next;
    cur_st = st;
    start = slash + 1;
  }
}

}

bool entry_path(std::string_view name, std::string *out) {
  std::string path(name);
  for (char &c : path) {
    if (c == '\\')
      c = '/';
  }
  if (path.empty() || path.front() == '/')
    return false;
  while (!path.empty() && path.back() == '/')
    path.pop_back();
  if (path.empty() || path.size() > rules::kMaxPath)
    return false;
  for (size_t start = 0;;) {
    const size_t slash = path.find('/', start);
    const std::string_view segment = std::string_view(path).substr(
        start, slash == std::string::npos ? std::string::npos : slash - start);
    if (!rules::new_name(segment))
      return false;
    if (slash == std::string::npos)
      break;
    start = slash + 1;
  }
  *out = std::move(path);
  return true;
}

Plan plan(const std::vector<Item> &items) {
  Plan result;
  if (items.size() > kMaxEntries) {
    result.error = "The zip has too many entries.";
    return result;
  }
  std::set<std::string> files;
  std::set<std::string> dirs;
  std::set<std::string> entries;
  for (const Item &item : items) {
    std::string rel;
    if (item.encrypted) {
      result.error = "The zip is password-protected.";
      return result;
    }
    if (!item.dir && !item.supported) {
      result.error =
          "The zip uses a compression method the console cannot unpack: " + item.name;
      return result;
    }
    if (!entry_path(item.name, &rel)) {
      result.error = "The zip has an unsafe entry: " + item.name;
      return result;
    }
    if (item.link) {
      ++result.skipped;
      result.paths.emplace_back();
      continue;
    }
    if (!entries.insert(rel).second) {
      result.error = "The zip has the same name twice: " + rel;
      return result;
    }
    for (size_t slash = rel.find('/'); slash != std::string::npos;
         slash = rel.find('/', slash + 1)) {
      const std::string up = rel.substr(0, slash);
      if (files.count(up) != 0) {
        result.error = "The zip has a file and a folder of the same name: " + up;
        return result;
      }
      dirs.insert(up);
    }
    if (item.dir ? files.count(rel) != 0 : dirs.count(rel) != 0) {
      result.error = "The zip has the same name twice: " + rel;
      return result;
    }
    if (item.dir) {
      dirs.insert(rel);
    } else {
      files.insert(rel);
      if (item.size > UINT64_MAX - result.bytes) {
        result.error = "The zip's sizes are damaged.";
        return result;
      }
      result.bytes += item.size;
    }
    result.paths.push_back(std::move(rel));
  }
  return result;
}

Err plan_file(const std::string &real, Plan *out) {
  Reader reader;
  return open_zip(real, reader, out);
}

Err zip_tree(tree::Walk &walk, const std::vector<std::string> &srcs, const std::string &dir,
             const struct stat &dir_st, const std::string &name, bool rename, std::string *made,
             std::string *why) {
  made->clear();
  std::string part;
  struct stat part_st {};
  Writer writer{{}, {}, walk, 0};
  Err e = tree::open_part(dir, name, &part, &writer.out.fd, &part_st, &dir_st);
  if (e != Err::None)
    return e;
  writer.zip.m_pWrite = write_at;
  writer.zip.m_pIO_opaque = &writer.out;
  if (!mz_zip_writer_init_v2(&writer.zip, 0, 0)) {
    close(writer.out.fd);
    rules::drop(part, part_st);
    return Err::Io;
  }
  for (const std::string &src : srcs) {
    struct stat st {};
    if (lstat_retry(src.c_str(), &st) != 0) {
      e = from_errno(errno);
      break;
    }
    walk.dev = st.st_dev;
    if ((e = add(writer, src, base_name(src), 0)) != Err::None)
      break;
  }
  if (writer.entries > kMaxEntries)
    *why = "too_many";
  if (e == Err::None && !mz_zip_writer_finalize_archive(&writer.zip))
    e = zip_err(writer.out);
  mz_zip_writer_end(&writer.zip);
  if (e == Err::None && fsync_retry(writer.out.fd) != 0)
    e = from_errno(errno);
  close(writer.out.fd);
  if (e == Err::None)
    e = rules::commit_file(part, dir, name, rename, made, &dir_st);
  if (e != Err::None) {
    rules::drop(part, part_st);
    made->clear();
  }
  return e;
}

Err unzip_tree(tree::Walk &walk, const std::string &real, const std::string &dir,
               const struct stat &dir_st, const std::string &name, bool rename, std::string *made,
               std::string *why) {
  made->clear();
  Reader reader;
  Plan parsed;
  Err e = open_zip(real, reader, &parsed);
  if (e != Err::None) {
    if (!parsed.error.empty())
      *why = "bad_zip";
    return e;
  }
  if ((e = tree::room(dir, parsed.bytes, walk.margin)) != Err::None ||
      (e = rules::make_dir(dir, name, rename, made, &dir_st)) != Err::None)
    return e;
  struct stat top {};
  if (lstat_retry(made->c_str(), &top) != 0)
    e = from_errno(errno);
  walk.skipped += parsed.skipped;
  for (size_t i = 0; e == Err::None && i < parsed.paths.size(); ++i) {
    if (cancelled(walk)) {
      e = Err::Io;
    } else if (!parsed.paths[i].empty()) {
      e = place(walk, reader, static_cast<mz_uint>(i), *made, top, parsed.paths[i],
                mz_zip_reader_is_file_a_directory(&reader.zip, static_cast<mz_uint>(i)) != 0,
                why);
    }
  }
  if (e != Err::None) {
    tree::Walk undo;
    undo.dev = dir_st.st_dev;
    (void)tree::remove_tree(undo, dir, dir_st, base_name(*made));
    made->clear();
  }
  return e;
}

}
