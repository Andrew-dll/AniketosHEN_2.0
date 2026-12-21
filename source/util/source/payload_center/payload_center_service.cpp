#include "payload_center/payload_center_service.hpp"

#include "payload_center/payload_center_icons.hpp"
#include "payload_center/payload_center_install.hpp"
#include "payload_center/payload_center_store.hpp"

#include <aniketos/payload_catalog.hpp>
#include <aniketos/payload_catalog_policy.hpp>
#include <aniketos/payload_sources_json.hpp>
#include <aniketos/platform.h>

extern "C" {
#include <sha256.h>
}

#include <algorithm>
#include <ctime>
#include <dirent.h>
#include <memory>
#include <pthread.h>
#include <set>
#include <string>
#include <unistd.h>
#include <utility>
#include <vector>

namespace aniketos::payload_center {
namespace {

std::string sha256_hex(const std::string &body) {
  SHA256_CTX ctx{};
  sha256_init(&ctx);
  sha256_update(&ctx, reinterpret_cast<const uint8_t *>(body.data()),
                body.size());
  uint8_t digest[32] = {};
  sha256_final(&ctx, digest);
  static constexpr char kHex[] = "0123456789abcdef";
  std::string out(64, '0');
  for (std::size_t i = 0; i < 32; ++i) {
    out[i * 2] = kHex[digest[i] >> 4];
    out[i * 2 + 1] = kHex[digest[i] & 0x0f];
  }
  return out;
}

struct WorkerArg {
  Service *service = nullptr;
  bool refresh = false;
  std::string source_id;
  std::string item_id;
  std::string url;
  bool replace = false;
  uint32_t task_id = 0;
};

void *worker_thunk(void *raw) {
  std::unique_ptr<WorkerArg> arg(static_cast<WorkerArg *>(raw));
  if (arg->refresh)
    arg->service->worker_refresh(std::move(arg->source_id), arg->task_id);
  else
    arg->service->worker_install(std::move(arg->source_id),
                                 std::move(arg->item_id), std::move(arg->url),
                                 arg->replace, arg->task_id);
  return nullptr;
}

void progress_thunk(const char *phase, uint64_t completed, uint64_t total,
                    void *user) {
  static_cast<Service *>(user)->note_progress(phase, completed, total);
}

bool cancel_thunk(void *user) {
  return static_cast<Service *>(user)->cancellation_requested();
}

const aniketos::payload_catalog::Source *find_source(
    const aniketos::payload_catalog::SourcesFile &sources,
    const std::string &source_id) {
  if (source_id.empty())
    return sources.sources.empty() ? nullptr : &sources.sources.front();
  for (const auto &source : sources.sources) {
    if (source.url == source_id ||
        aniketos::payload_catalog::source_hash8(source.url) == source_id)
      return &source;
  }
  return nullptr;
}

std::string normalize_error(const std::string &error) {
  if (error == "unavailable")
    return "network";
  if (error == "no_space")
    return "space";
  if (error.empty())
    return "network";
  return error;
}

std::string name_from_url(const std::string &url) {
  const std::size_t query = url.find_first_of("?#");
  const std::string clean = url.substr(0, query);
  const std::size_t slash = clean.find_last_of('/');
  const std::string name =
      slash == std::string::npos ? clean : clean.substr(slash + 1);
  return name.empty() ? std::string("payload.elf") : name;
}

std::string stem_from_filename(std::string name) {
  const std::size_t dot = name.find_last_of('.');
  if (dot != std::string::npos) {
    const std::string extension =
        aniketos::payload_catalog::ascii_lower(name.substr(dot));
    if (extension == ".elf" || extension == ".bin")
      name.resize(dot);
  }
  return name.empty() ? std::string("payload") : name;
}

bool write_catalog(const std::string &source_url, const std::string &body) {
  CacheStatus status;
  status.url = source_url;
  status.fetched_at = static_cast<long long>(std::time(nullptr));
  status.bytes = body.size();
  status.sha256 = sha256_hex(body);
  return write_catalog_cache(source_url, body, status);
}

std::set<std::string> configured_source_hashes(
    const aniketos::payload_catalog::SourcesFile &sources) {
  std::set<std::string> hashes;
  for (const auto &source : sources.sources)
    hashes.insert(aniketos::payload_catalog::source_hash8(source.url));
  return hashes;
}

bool cache_entry_source_hash(const std::string &name, std::string *hash) {
  std::size_t prefix_length = 0;
  if (name.rfind("catalog-", 0) == 0)
    prefix_length = 8;
  else if (name.rfind("icons-", 0) == 0)
    prefix_length = 6;
  else
    return false;
  const std::size_t end = name.find('.', prefix_length);
  if (end == std::string::npos || end <= prefix_length)
    return false;
  *hash = name.substr(prefix_length, end - prefix_length);
  return true;
}

void prune_unconfigured_cache() {
  aniketos::payload_catalog::SourcesFile sources =
      aniketos::payload_catalog::default_sources();
  (void)aniketos::payload_catalog::load_sources_file(kSourcesPath, &sources);
  const std::set<std::string> keep = configured_source_hashes(sources);
  DIR *dir = opendir(kCacheDir);
  if (!dir)
    return;
  struct dirent *entry = nullptr;
  while ((entry = readdir(dir)) != nullptr) {
    const std::string name = entry->d_name;
    std::string hash;
    if (!cache_entry_source_hash(name, &hash))
      continue;
    if (keep.count(hash))
      continue;
    const std::string path = std::string(kCacheDir) + "/" + name;
    (void)unlink(path.c_str());
  }
  closedir(dir);
}

std::string refresh_error_text(const std::string &error) {
  if (error == "io")
    return aniketos_notify_tr("payload_center.error.catalog_io");
  return error;
}

bool load_or_fetch_catalog(const std::string &source_url, std::string *body,
                           aniketos::payload_catalog::Catalog *catalog,
                           std::string *error) {
  if (read_catalog_cache(source_url, body, nullptr)) {
    const auto cached = aniketos::payload_catalog::parse_catalog(*body);
    if (cached.ok) {
      *catalog = cached.catalog;
      return true;
    }
    body->clear();
  }
  if (!fetch_source_catalog(source_url, body, error))
    return false;
  (void)write_catalog(source_url, *body);
  const auto parsed = aniketos::payload_catalog::parse_catalog(*body);
  if (!parsed.ok) {
    if (error)
      *error = "protocol";
    return false;
  }
  *catalog = parsed.catalog;
  return true;
}

}

Service &Service::instance() {
  static Service service;
  return service;
}

Service::Service() = default;
Service::~Service() = default;

Status Service::status() const {
  std::lock_guard<std::mutex> lock(mu_);
  return status_;
}

bool Service::cancellation_requested() const {
  std::lock_guard<std::mutex> lock(mu_);
  return cancel_requested_;
}

void Service::note_progress(const char *phase, uint64_t completed,
                            uint64_t total) {
  std::lock_guard<std::mutex> lock(mu_);
  if (!running_ || cancel_requested_)
    return;
  if (phase && phase[0])
    status_.phase = phase;
  status_.completed = completed;
  status_.total = total;
  if (status_.phase == "start") {
    status_.progress = 0;
  } else if (total > 0) {
    const uint64_t percent = completed * 100ull / total;
    status_.progress = static_cast<int>(percent > 100ull ? 100ull : percent);
  } else if (status_.phase == "verify" || status_.phase == "install" ||
             status_.phase == "cleanup") {
    status_.progress = 100;
  } else {
    status_.progress = -1;
  }
}

void Service::finish(Status::State state, const std::string &error) {
  std::lock_guard<std::mutex> lock(mu_);
  status_.state = state;
  status_.error = error;
  status_.phase = state == Status::State::Ok ? "cleanup" : status_.phase;
  if (state == Status::State::Ok)
    status_.progress = 100;
  running_ = false;
  cancel_requested_ = false;
}

bool Service::cancel(uint32_t task_id) {
  std::lock_guard<std::mutex> lock(mu_);
  if (!running_ || cancel_requested_ || task_id == 0 ||
      task_id != status_.task_id)
    return false;
  cancel_requested_ = true;
  status_.phase = "cleanup";
  status_.progress = -1;
  return true;
}

Service::StartResult Service::refresh(const std::string &source_id,
                                      uint32_t *task_id) {
  return start(JobKind::Refresh, source_id, {}, {}, false, task_id);
}

Service::StartResult Service::install(const std::string &source_id,
                                      const std::string &item_id, bool replace,
                                      uint32_t *task_id) {
  return start(JobKind::Install, source_id, item_id, {}, replace, task_id);
}

Service::StartResult Service::install_url(const std::string &url, bool replace,
                                          uint32_t *task_id) {
  return start(JobKind::Install, {}, {}, url, replace, task_id);
}

Service::StartResult Service::start(JobKind kind, std::string source_id,
                                    std::string item_id, std::string url,
                                    bool replace, uint32_t *task_id) {
  (void)ensure_layout();
  prune_unconfigured_cache();
  std::lock_guard<std::mutex> lock(mu_);
  if (running_) {
    if (task_id)
      *task_id = status_.task_id;
    return StartResult::AlreadyRunning;
  }
  if (kind == JobKind::Install && url.empty() &&
      (source_id.empty() || item_id.empty()))
    return StartResult::Rejected;
  if (kind == JobKind::Install && !url.empty() &&
      (!aniketos::payload_catalog::is_https_url(url) ||
       !aniketos::payload_catalog::valid_url(url)))
    return StartResult::Rejected;
  if (next_task_id_ >= 0x7fffffffu)
    next_task_id_ = 1;
  else
    ++next_task_id_;
  running_ = true;
  cancel_requested_ = false;
  status_ = {};
  status_.state = Status::State::Running;
  status_.task_id = next_task_id_;
  status_.phase = "start";
  status_.progress = 0;
  if (task_id)
    *task_id = next_task_id_;
  auto *arg = new WorkerArg{this, kind == JobKind::Refresh,
                            std::move(source_id), std::move(item_id),
                            std::move(url), replace, next_task_id_};
  pthread_t thread;
  if (pthread_create(&thread, nullptr, worker_thunk, arg) != 0) {
    delete arg;
    running_ = false;
    status_.state = Status::State::Error;
    status_.error = "busy";
    return StartResult::Rejected;
  }
  pthread_detach(thread);
  return StartResult::Started;
}

void Service::worker_refresh(std::string source_id, uint32_t) {
  if (!ensure_layout()) {
    aniketos_notify(true, "notify.payload_center.catalog_failed_fmt",
                    aniketos_notify_tr("payload_center.error.catalog_io"));
    finish(Status::State::Error, "io");
    return;
  }
  note_progress("start", 0, 0);
  aniketos::payload_catalog::SourcesFile sources;
  (void)aniketos::payload_catalog::load_sources_file(kSourcesPath, &sources);
  prune_unconfigured_cache();
  std::vector<const aniketos::payload_catalog::Source *> selected;
  if (source_id.empty()) {
    for (const auto &source : sources.sources)
      selected.push_back(&source);
  } else {
    const auto *source = find_source(sources, source_id);
    if (source)
      selected.push_back(source);
  }
  if (selected.empty()) {
    aniketos_notify(true, "notify.payload_center.catalog_failed_fmt",
                    refresh_error_text("rejected").c_str());
    finish(Status::State::Error, "rejected");
    return;
  }
  std::size_t succeeded = 0;
  std::string last_error = "network";
  for (std::size_t i = 0; i < selected.size(); ++i) {
    if (cancellation_requested()) {
      finish(Status::State::Error, "cancelled");
      return;
    }
    const auto &source = *selected[i];
    {
      std::lock_guard<std::mutex> lock(mu_);
      status_.item = source.name;
    }
    note_progress("download", i, selected.size());
    std::string body;
    std::string error;
    if (!fetch_source_catalog(source.url, &body, &error)) {
      last_error = normalize_error(error);
      continue;
    }
    if (cancellation_requested()) {
      finish(Status::State::Error, "cancelled");
      return;
    }
    const auto parsed = aniketos::payload_catalog::parse_catalog(body);
    if (!parsed.ok) {
      last_error = "protocol";
      continue;
    }
    if (!write_catalog(source.url, body)) {
      last_error = "io";
      continue;
    }
    std::vector<IconSourceItem> icons;
    icons.reserve(parsed.catalog.items.size());
    for (const auto &item : parsed.catalog.items)
      icons.push_back({item.icon_key, item.name, item.url});
    std::string icons_url = parsed.catalog.icons_url;
    const bool inline_icons = icons_url.rfind("data:image/", 0) == 0;
    if (!icons_url.empty() && !inline_icons &&
        !aniketos::payload_catalog::is_https_url(icons_url))
      icons_url =
          aniketos::payload_catalog::resolve_url(source.url, icons_url);
    if (!icons_url.empty() && !inline_icons &&
        (!aniketos::payload_catalog::is_https_url(icons_url) ||
         !aniketos::payload_catalog::valid_url(icons_url)))
      icons_url.clear();
    if (icons_refresh_due(source.url)) {
      note_progress("install", i, selected.size());
      std::string icon_error;
      if (!refresh_icons(source.url, icons_url, icons, &icon_error)) {
        last_error = normalize_error(icon_error);
        continue;
      }
    }
    ++succeeded;
  }
  if (cancellation_requested()) {
    finish(Status::State::Error, "cancelled");
    return;
  }
  if (succeeded == 0) {
    aniketos_notify(true, "notify.payload_center.catalog_failed_fmt",
                    refresh_error_text(last_error).c_str());
    finish(Status::State::Error, last_error);
  } else {
    aniketos_notify(true, "notify.payload_center.catalog_ok");
    finish(Status::State::Ok, {});
  }
}

void Service::worker_install(std::string source_id, std::string item_id,
                             std::string url, bool replace, uint32_t) {
  if (!ensure_layout()) {
    finish(Status::State::Error, "io");
    return;
  }
  note_progress("start", 0, 0);
  InstallRequest request;
  request.replace = replace;
  if (!url.empty()) {
    request.from_url = true;
    request.url = url;
    request.filename = name_from_url(url);
    request.name = stem_from_filename(request.filename);
    request.item_id = aniketos::payload_catalog::slug(request.name);
    request.source_name = "URL";
    request.source_url = url;
    request.match_key = url + "#" + request.item_id;
  } else {
    aniketos::payload_catalog::SourcesFile sources;
    (void)aniketos::payload_catalog::load_sources_file(kSourcesPath, &sources);
    const auto *source = find_source(sources, source_id);
    if (!source) {
      finish(Status::State::Error, "rejected");
      return;
    }
    std::string body;
    aniketos::payload_catalog::Catalog catalog;
    std::string error;
    if (!load_or_fetch_catalog(source->url, &body, &catalog, &error)) {
      finish(Status::State::Error, normalize_error(error));
      return;
    }
    const auto found = std::find_if(
        catalog.items.begin(), catalog.items.end(),
        [&](const aniketos::payload_catalog::Item &item) {
          return item.id == item_id;
        });
    if (found == catalog.items.end()) {
      finish(Status::State::Error, "rejected");
      return;
    }
    if (found->insecure || found->unsupported_binary) {
      finish(Status::State::Error, "rejected");
      return;
    }
    request.source_id = aniketos::payload_catalog::source_hash8(source->url);
    request.source_url = source->url;
    request.source_name = source->name;
    request.item_id = found->id;
    request.name = found->name;
    request.filename = found->filename;
    request.url = found->url;
    request.checksum = found->checksum;
    request.has_checksum = found->has_checksum;
    request.version = found->version;
    request.last_update = found->last_update;
    request.category = found->category;
    request.icon_key = found->icon_key;
    request.match_key =
        aniketos::payload_catalog::item_match_key(*found, source->url);
  }
  {
    std::lock_guard<std::mutex> lock(mu_);
    status_.item = request.name;
  }
  if (cancellation_requested()) {
    finish(Status::State::Error, "cancelled");
    return;
  }
  const InstallResult result =
      install_payload(request, progress_thunk, this, cancel_thunk, this);
  if (result.ok) {
    {
      std::lock_guard<std::mutex> lock(mu_);
      status_.identity = result.identity;
    }
    finish(Status::State::Ok, {});
    return;
  }
  finish(Status::State::Error, result.error);
}

}
