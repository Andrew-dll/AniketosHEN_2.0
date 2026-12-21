#include "x5guard/dumper.hpp"

#include "aniketos_shell/hardware/firmware_version.hpp"
#include "aniketos_ui/small_file.hpp"
#include "toolbox_i18n.hpp"
#include "x5guard/diag.hpp"
#include "x5guard/guard_banner.hpp"

#include <aniketos/distribution.h>
#include <aniketos/fs.h>
#include <aniketos/settings.hpp>
#include <sha1.hpp>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <mutex>
#include <set>
#include <string>
#include <sys/stat.h>

extern aniketos::Settings g_settings;

namespace X5Guard::Dumper {
namespace {

constexpr const char *kRoot = ANIKETOS_DIST_USER_DATA_ROOT "/dumps/rnps";
constexpr size_t kMaxIndexField = 48;
constexpr size_t kMaxAppField = 160;

std::atomic<int> s_saved{0};
std::mutex s_dump_mutex;
std::set<std::string> s_seen;
thread_local const std::string *t_loading_app = nullptr;

const std::string &firmware_folder() {
  static const std::string folder = [] {
    OrbisKernelSwVersion version{};
    const std::string fw =
        AniketosShell::Firmware::Read(version)
            ? AniketosShell::Firmware::Short(version)
            : std::string();
    return std::string(kRoot) + "/" + (fw.empty() ? "unknown" : fw);
  }();
  return folder;
}

std::string sha1_hex(const unsigned char *data, size_t size) {
  constexpr uint32_t kChunk = 0x10000000;
  SHA1_CTX ctx;
  unsigned char digest[20];
  SHA1Init(&ctx);
  for (size_t done = 0; done < size;) {
    const size_t remaining = size - done;
    const uint32_t step =
        static_cast<uint32_t>(remaining > kChunk ? kChunk : remaining);
    SHA1Update(&ctx, data + done, step);
    done += step;
  }
  SHA1Final(digest, &ctx);
  char hex[41];
  for (int i = 0; i < 20; ++i)
    std::snprintf(hex + i * 2, 3, "%02x", digest[i]);
  return hex;
}

std::string sanitize_field(const std::string &value, bool keep_spaces,
                           size_t max_length) {
  if (value.empty())
    return "?";
  const size_t length = value.size() < max_length ? value.size() : max_length;
  std::string out = value.substr(0, length);
  for (char &c : out) {
    const unsigned char byte = static_cast<unsigned char>(c);
    if (byte < ' ' || byte > '~' || byte == '"' ||
        (!keep_spaces && byte == ' '))
      c = '_';
  }
  return out;
}

struct PendingBanner {
  int saved = 0;
  std::string last;
  std::string detail;
  std::string failed;
};
std::mutex s_banner_mutex;
PendingBanner s_pending_banner;

std::string megabytes_text(size_t bytes) {
  char text[32];
  std::snprintf(text, sizeof(text), "%.1f MB", bytes / (1024.0 * 1024.0));
  return text;
}

const char *format_label(const char *format) {
  if (std::strcmp(format, "hermes") == 0)
    return "Hermes";
  if (std::strcmp(format, "ram-bundle") == 0)
    return "RAM bundle";
  if (std::strcmp(format, "js") == 0)
    return "JS";
  return format;
}

void record_failure(const std::string &name, const char *step) {
  std::lock_guard<std::mutex> hold(s_banner_mutex);
  s_pending_banner.failed = name + " (" + step + ")";
}

std::string timestamp_text() {
  char text[32] = "?";
  const std::time_t now = std::time(nullptr);
  struct tm local {};
  if (localtime_r(&now, &local))
    strftime(text, sizeof(text), "%Y-%m-%d %H:%M:%S", &local);
  return text;
}

bool same_size_on_disk(const std::string &path, size_t size) {
  struct stat info {};
  return stat(path.c_str(), &info) == 0 && S_ISREG(info.st_mode) &&
         info.st_size >= 0 && static_cast<size_t>(info.st_size) == size;
}

void append_index_line(const std::string &line) {
  const std::string path = firmware_folder() + "/index.txt";
  FILE *file = std::fopen(path.c_str(), "a");
  if (!file)
    return;
  std::fputs(line.c_str(), file);
  std::fputc('\n', file);
  std::fclose(file);
  chmod(path.c_str(), 0644);
}

bool read_manifest(const std::string &title, Manifest *out) {
  std::string text;
  return !title.empty() &&
         AniketosUI::ReadSmallFile(
             "/system_ex/rnps/apps/" + title + "/manifest.json", 16 * 1024,
             text) &&
         ParseManifest(text.data(), text.size(), out);
}

}

const char *Folder() { return ANIKETOS_DIST_DATA_ROOT "/dumps/rnps"; }

int SavedCount() { return s_saved.load(std::memory_order_relaxed); }

void SetLoadingApp(const std::string *app) { t_loading_app = app; }

void ForgetSaved() {
  std::lock_guard<std::mutex> lock(s_dump_mutex);
  s_seen.clear();
}

void OnDecrypted(const unsigned char *data, size_t size) {
  if (!g_settings.x5guard_dumper || !data || !size)
    return;
  const Payload payload = Inspect(data, size);
  const std::string app = t_loading_app ? *t_loading_app : std::string();
  const std::string size_text = std::to_string(payload.size);
  const std::string title = TitleId(app);
  Manifest manifest;
  const bool versioned = read_manifest(title, &manifest);
  std::string name = versioned ? VersionedName(manifest, title)
                               : FileName(app) + "_" + size_text;
  const std::string folder = firmware_folder();
  std::string path = folder + "/" + name + payload.extension;

  std::lock_guard<std::mutex> lock(s_dump_mutex);
  if (!s_seen.insert(name + "|" + size_text).second)
    return;
  struct stat existing {};
  if (versioned && stat(path.c_str(), &existing) == 0 &&
      (!S_ISREG(existing.st_mode) || existing.st_size < 0 ||
       static_cast<size_t>(existing.st_size) != payload.size)) {
    name += "_" + size_text;
    path = folder + "/" + name + payload.extension;
  }
  if (same_size_on_disk(path, payload.size))
    return;
  if (!Diag::Note(Diag::Kind::File, "dump folder",
                  mkdir_tree(folder.c_str()), folder, "Dumper")) {
    record_failure(name, "mkdir");
    return;
  }
  const unsigned char *bytes = data + payload.offset;
  if (!write_file_atomic(path.c_str(), bytes, payload.size)) {
    record_failure(name, "write");
    return;
  }
  chmod(path.c_str(), 0644);
  (void)s_saved.fetch_add(1, std::memory_order_relaxed);
  std::string version;
  if (versioned) {
    version =
        " version=" + sanitize_field(manifest.version, false, kMaxIndexField) +
        " rnps=" + sanitize_field(manifest.rnps, false, kMaxIndexField) +
        " commit=" +
        sanitize_field(manifest.commit.substr(0, 8), false, kMaxIndexField);
  }
  const std::string line_timestamp = timestamp_text();
  const std::string app_text = sanitize_field(app, true, kMaxAppField);
  const std::string digest = sha1_hex(bytes, payload.size);
  char line[768];
  std::snprintf(line, sizeof(line),
                "%s app=\"%s\" file=%s%s%s format=%s container=%zu "
                "payload@0x%zx size=%zu sha1=%s",
                line_timestamp.c_str(), app_text.c_str(), name.c_str(),
                payload.extension, version.c_str(), payload.format, size,
                payload.offset, payload.size, digest.c_str());
  append_index_line(line);
  {
    std::lock_guard<std::mutex> hold(s_banner_mutex);
    s_pending_banner.saved++;
    s_pending_banner.last =
        versioned
            ? sanitize_field(manifest.name, true, kMaxAppField) + " " +
                  sanitize_field(manifest.version, false, kMaxIndexField)
            : name;
    s_pending_banner.detail =
        megabytes_text(payload.size) + ", " + format_label(payload.format);
  }
}

void ShowPendingBanner() {
  PendingBanner shown;
  {
    std::lock_guard<std::mutex> hold(s_banner_mutex);
    if (!s_pending_banner.saved && s_pending_banner.failed.empty())
      return;
    shown = s_pending_banner;
    s_pending_banner = PendingBanner();
  }
  const std::string head = BannerPrefix() + " " +
                           toolbox_i18n::tr("x5guard.dump.title") + ": ";
  std::string body;
  if (!shown.failed.empty()) {
    body = toolbox_i18n::format("x5guard.dump.banner_failed_fmt",
                                shown.failed.c_str());
  } else if (shown.saved == 1) {
    body = toolbox_i18n::format("x5guard.dump.banner_one_fmt",
                                shown.last.c_str(), shown.detail.c_str());
  } else {
    const std::string saved_text = std::to_string(shown.saved);
    body = toolbox_i18n::format("x5guard.dump.banner_many_fmt",
                                saved_text.c_str(), shown.last.c_str(),
                                shown.detail.c_str());
  }
  (void)ShowBanner(head + body);
}

}
