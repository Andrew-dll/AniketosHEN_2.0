#include "connect/saves_archive.hpp"

#include <miniz.h>

#include <cstdio>
#include <utility>
#include <sys/stat.h>
#include <unistd.h>

namespace web::saves {
namespace {

bool is_symlink(const mz_zip_archive_file_stat &info) {
  return (static_cast<mode_t>(info.m_external_attr >> 16) & S_IFMT) == S_IFLNK;
}

bool open_checked(mz_zip_archive *zip, const std::string &path, const std::string &title,
                  bool ps4_target, remote_saves::Plan *plan, std::string *error) {
  if (!mz_zip_reader_init_file(zip, path.c_str(), 0)) {
    *error = "This is not a zip file, or it is damaged.";
    return false;
  }
  const mz_uint file_count = mz_zip_reader_get_num_files(zip);
  std::vector<remote_saves::Entry> entries;
  for (mz_uint i = 0; i < file_count && i <= remote_saves::kMaxEntries; ++i) {
    mz_zip_archive_file_stat info{};
    if (!mz_zip_reader_file_stat(zip, i, &info)) {
      *error = "The zip's file list is damaged.";
      mz_zip_reader_end(zip);
      return false;
    }
    remote_saves::Entry entry;
    entry.name = info.m_filename;
    entry.size = info.m_uncomp_size;
    entry.dir = info.m_is_directory;
    entry.link = is_symlink(info);
    entry.encrypted = info.m_is_encrypted;
    entry.supported = info.m_is_supported;
    entries.push_back(std::move(entry));
  }
  *plan = remote_saves::plan_zip(entries, title, ps4_target);
  if (plan->error.empty())
    return true;
  *error = plan->error;
  mz_zip_reader_end(zip);
  return false;
}
}

bool write_zip(const std::string &zip_path, const std::string &dir, const std::string &title,
               const std::vector<std::string> &names, const std::string &manifest,
               Progress progress, void *user, std::string *error) {
  if (manifest.size() > remote_saves::kMaxManifest) {
    *error = "The backup file could not be made.";
    return false;
  }
  const std::string partial_path = zip_path + ".part";
  mz_zip_archive zip{};
  if (!mz_zip_writer_init_file(&zip, partial_path.c_str(), 0)) {
    *error = "The backup file could not be made.";
    return false;
  }
  bool good = mz_zip_writer_add_mem(&zip, remote_saves::kManifest, manifest.data(), manifest.size(),
                                    MZ_NO_COMPRESSION);
  if (!good)
    *error = "The backup file could not be made.";
  uint64_t done = 0;
  for (size_t i = 0; good && i < names.size(); ++i) {
    const std::string source_path = dir + "/" + names[i];
    struct stat info {};
    good = lstat(source_path.c_str(), &info) == 0 && S_ISREG(info.st_mode) &&
           mz_zip_writer_add_file(&zip, (title + "/" + names[i]).c_str(), source_path.c_str(),
                                  nullptr, 0, MZ_NO_COMPRESSION);
    if (!good) {
      *error = "Could not copy " + names[i] + ".";
      break;
    }
    done += static_cast<uint64_t>(info.st_size);
    if (progress)
      progress(done, user);
  }
  if (good && !mz_zip_writer_finalize_archive(&zip)) {
    *error = "The backup file could not be finished (is /data full?).";
    good = false;
  }
  mz_zip_writer_end(&zip);
  if (good && rename(partial_path.c_str(), zip_path.c_str()) != 0) {
    *error = "The backup file could not be saved.";
    good = false;
  }
  if (!good)
    (void)unlink(partial_path.c_str());
  return good;
}

bool check_zip(const std::string &zip_path, const std::string &title, bool ps4_target,
               remote_saves::Plan *plan, std::string *manifest, std::string *error) {
  manifest->clear();
  mz_zip_archive zip{};
  if (!open_checked(&zip, zip_path, title, ps4_target, plan, error))
    return false;
  bool good = true;
  if (plan->manifest >= 0) {
    size_t size = 0;
    void *data =
        mz_zip_reader_extract_to_heap(&zip, static_cast<mz_uint>(plan->manifest), &size, 0);
    if (data && size <= remote_saves::kMaxManifest) {
      manifest->assign(static_cast<const char *>(data), size);
    } else {
      *error = "The zip's aniketos-save.json could not be read.";
      good = false;
    }
    if (data)
      mz_free(data);
  }
  if (good && !mz_zip_validate_archive(&zip, 0)) {
    manifest->clear();
    *error = "This is not a zip file, or it is damaged.";
    good = false;
  }
  mz_zip_reader_end(&zip);
  return good;
}

bool extract_zip(const std::string &zip_path, const std::string &title, bool ps4_target,
                 const std::string &dest_dir, Progress progress, void *user,
                 std::vector<std::string> *names, std::string *error) {
  names->clear();
  mz_zip_archive zip{};
  remote_saves::Plan plan;
  if (!open_checked(&zip, zip_path, title, ps4_target, &plan, error))
    return false;
  uint64_t done = 0;
  bool good = true;
  for (size_t i = 0; good && i < plan.files.size(); ++i) {
    const std::string &name = plan.names[i];
    const std::string destination = dest_dir + "/" + name;
    const mz_uint index = static_cast<mz_uint>(plan.files[i]);
    if (!mz_zip_reader_extract_to_file(&zip, index, destination.c_str(), 0)) {
      (void)unlink(destination.c_str());
      *error = "Could not unpack " + name + " (damaged zip or the disk is full).";
      good = false;
      break;
    }
    names->push_back(name);
    mz_zip_archive_file_stat info{};
    if (mz_zip_reader_file_stat(&zip, index, &info))
      done += info.m_uncomp_size;
    if (progress)
      progress(done, user);
  }
  mz_zip_reader_end(&zip);
  return good;
}
}
