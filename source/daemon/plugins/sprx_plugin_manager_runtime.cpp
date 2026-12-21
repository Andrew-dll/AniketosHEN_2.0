#include "sprx_plugin_manager_runtime.hpp"

#include "aniketos_backend/aniketos_plugin_autoload.hpp"
#include "aniketos_backend/aniketos_plugin_early_load.hpp"
#include "aniketos_backend/aniketos_plugin_rules.hpp"
#include "daemon_mounts.hpp"
#include "daemon_ops.hpp"
#include "globalconf.hpp"
#include "kbm_service.hpp"

#include <aniketos/notify.h>
#include <aniketos/notify_i18n.h>
#include <aniketos/payload.h>
#include <aniketos/plugin_folder.hpp>
#include <aniketos/proc_query.h>
#include <aniketos/sprx_loader.hpp>
#include <aniketos/sprx_plugin_manager.hpp>

#include <ps5/kernel.h>

#include <dirent.h>
#include <fcntl.h>
#include <pthread.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace aniketos::daemon::sprx_plugins {
namespace {

namespace pl = aniketos::pluginloader;
namespace sprx = aniketos::sprx;
namespace backend = aniketos::daemon::backend;

constexpr size_t kMaxInventoryBindings = 64;
constexpr size_t kMaxInventoryTitles = 64;
constexpr size_t kMaxSyntheticIdLength = 80;

std::string file_name_of(std::string_view path) {
  const size_t slash = path.find_last_of('/');
  if (slash == std::string_view::npos) return std::string(path);
  return std::string(path.substr(slash + 1));
}

class CurrentGameTarget final : public sprx::ISprxTargetProvider {
public:
  bool current(sprx::SprxTarget *out) noexcept override {
    if (!out) return false;
    std::string title_id;
    int app_id = -1;
    const int pid = get_game_pid();
    if (pid <= 1 || !Get_Running_App_TID(title_id, app_id)) return false;
    out->pid = static_cast<pid_t>(pid);
    out->title_id = std::move(title_id);
    return true;
  }
};

class PreparedTargetAccess final : public sprx::ITargetAccessPolicy {
public:
  sprx::AccessResult prepare(pid_t pid, std::string_view) noexcept override {
    if (pid <= 1 || !aniketos_proc_is_alive(pid) || kernel_get_proc(pid) == 0)
      return {sprx::AccessStatus::PrepareFailed};
    if (kernel_get_ucred_uid(pid) != 0 && !app_jailbreak_elevate_pid(pid))
      return {sprx::AccessStatus::Denied};
    return {sprx::AccessStatus::Allowed};
  }

  sprx::AccessResult restore(pid_t pid, std::string_view) noexcept override {
    return pid > 1 && aniketos_proc_is_alive(pid)
               ? sprx::AccessResult{sprx::AccessStatus::Allowed}
               : sprx::AccessResult{sprx::AccessStatus::RestoreFailed};
  }
};

struct Runtime {
  std::mutex mutex;
  sprx::PtraceSprxRuntime transport;
  PreparedTargetAccess access;
  CurrentGameTarget target;
  sprx::SprxPluginManager manager;
  std::map<std::string, std::string> load_errors;

  Runtime() : manager(transport, access, target) {}
};

struct FolderFile {
  std::string id;
  std::string path;
};

std::vector<FolderFile> folder_files() {
  std::vector<FolderFile> files;
  DIR *directory = opendir(kFolder);
  if (!directory) return files;
  while (dirent *entry = readdir(directory)) {
    const std::string id = sprx::plugin_id_for_file(entry->d_name);
    if (id.empty()) continue;
    const std::string path = std::string(kFolder) + "/" + entry->d_name;
    struct stat info {};
    if (stat(path.c_str(), &info) != 0 || !S_ISREG(info.st_mode)) continue;
    files.push_back({id, path});
  }
  closedir(directory);
  std::sort(files.begin(), files.end(),
            [](const FolderFile &left, const FolderFile &right) {
              if (left.id != right.id) return left.id < right.id;
              return left.path < right.path;
            });
  return files;
}

void ensure_catalog() {
  (void)mkdir(kFolder, 0777);
  const int fd = open(kCatalogPath, O_WRONLY | O_CREAT | O_EXCL, 0644);
  if (fd >= 0) close(fd);
}

Runtime &runtime() {
  static Runtime value;
  return value;
}

std::string failure_text(const sprx::SprxPluginResult &item) {
  if (item.skipped_dependency) return "dependency failed";
  const char *status = sprx::load_status_name(item.load.status);
  if (item.load.status != sprx::LoadStatus::RemoteError) return status;
  char text[96];
  std::snprintf(text, sizeof(text), "%s 0x%08x", status,
                static_cast<uint32_t>(item.load.remote_result));
  return text;
}

void record_report(Runtime &current,
                   const sprx::SprxStartupReport &report) {
  for (const sprx::SprxPluginResult &item : report.results) {
    if (item.load.succeeded())
      current.load_errors.erase(item.id);
    else
      current.load_errors[item.id] = failure_text(item);
  }
}

void reload_catalog_locked(Runtime &current) {
  std::vector<std::string> imports{kGoldHenPluginsIniPath};
  if (!backend::plugins_ini_uses_aniketos_rules())
    imports.insert(imports.begin(), kPluginsIniPath);
  (void)current.manager.load_catalog(kCatalogPath, nullptr,
                                     std::move(imports));
}

void report_entry_failure(std::string_view title_id,
                          const std::string &reason) {
  const std::string text =
      "Plugins for " + std::string(title_id) + " were not loaded: " + reason;
  aniketos_notify(true, "%s", text.c_str());
}

void notify_loaded(const std::vector<pl::Plugin> &plugins,
                   const pl::Status &status) {
  if (!g_settings.snapshot().pluginloader_notify) return;
  constexpr size_t kMaxLines = 8;
  constexpr size_t kMaxTextBytes = 900;
  std::string lines;
  size_t line_count = 0;
  for (const pl::Plugin &plugin : plugins) {
    const auto state_it = status.find(plugin.name);
    if (state_it == status.end()) continue;
    if (++line_count > kMaxLines) {
      lines += "\n...";
      break;
    }
    const std::string &state = state_it->second;
    const char *key = state == "loaded"    ? "notify.pluginloader.loaded"
                      : state == "started" ? "notify.pluginloader.started"
                      : state == "running" ? "notify.pluginloader.running"
                                           : "notify.pluginloader.failed";
    std::string line = plugin.name;
    line += " [";
    line += pl::kind_name(plugin.kind);
    line += "] ";
    line += aniketos_notify_tr(key);
    if (line.size() > kMaxTextBytes) line.resize(kMaxTextBytes);
    const size_t separator = lines.empty() ? 0 : 1;
    if (lines.size() + separator + line.size() > kMaxTextBytes) {
      if (!lines.empty()) lines += "\n...";
      break;
    }
    if (!lines.empty()) lines.push_back('\n');
    lines += line;
  }
  if (!lines.empty())
    aniketos_notify(true, "notify.pluginloader.summary", lines.c_str());
}

sprx::SprxStartupReport load_early_entries(
    Runtime &current, pid_t pid, std::string_view title_id,
    const std::vector<sprx::SprxManifestEntry> &entries) {
  sprx::SprxStartupReport report;
  report.catalog_loaded = true;
  if (entries.empty()) return report;

  sprx::TitleIdAllowlist allowlist;
  if (!allowlist.add_exact(title_id)) {
    report.issues.push_back({0, {}, "invalid current target Title ID"});
    std::lock_guard<std::mutex> lock(current.mutex);
    record_report(current, report);
    return report;
  }

  sprx::SprxLoader loader(current.transport, current.access, allowlist);
  std::set<std::string> failed;
  for (const sprx::SprxManifestEntry &entry : entries) {
    sprx::SprxPluginResult item;
    item.id = entry.id;
    item.skipped_dependency = std::any_of(
        entry.dependencies.begin(), entry.dependencies.end(),
        [&failed](const std::string &dependency) {
          return failed.contains(dependency);
        });
    if (item.skipped_dependency) {
      failed.insert(item.id);
    } else {
      sprx::LoadRequest request;
      request.pid = pid;
      request.title_id.assign(title_id);
      request.path = entry.path;
      request.options.call_plugin_load = true;
      item.load = loader.load(request);
      if (!item.load.succeeded()) failed.insert(item.id);
    }
    report.results.push_back(std::move(item));
  }
  {
    std::lock_guard<std::mutex> lock(current.mutex);
    record_report(current, report);
  }
  return report;
}

void load_folder_early(Runtime &current, pid_t pid, std::string_view title_id,
                       const std::vector<pl::Plugin> &plugins) {
  pl::Status status;
  std::vector<sprx::SprxManifestEntry> modules;
  modules.reserve(plugins.size());
  for (const pl::Plugin &plugin : plugins) {
    if (plugin.kind == pl::Kind::Elf) continue;
    sprx::SprxManifestEntry entry;
    entry.id = plugin.name;
    entry.path = plugin.path;
    modules.push_back(std::move(entry));
  }
  if (!modules.empty()) {
    const sprx::SprxStartupReport report =
        load_early_entries(current, pid, title_id, modules);
    for (const sprx::SprxPluginResult &item : report.results)
      status[item.id] = item.load.succeeded() ? "loaded" : failure_text(item);
  }
  for (const pl::Plugin &plugin : plugins) {
    if (plugin.kind != pl::Kind::Elf) continue;
    char key[ANIKETOS_PAYLOAD_IDENTITY_SIZE];
    if (!aniketos_payload_identity_from_path(plugin.path.c_str(), key,
                                             sizeof(key))) {
      status[plugin.name] = "invalid path";
      continue;
    }
    const std::string file_name = file_name_of(plugin.path);
    if (aniketos_payload_running(key))
      status[plugin.name] = "running";
    else
      status[plugin.name] =
          aniketos_payload_load_with_key(plugin.path.c_str(), file_name.c_str(),
                                         key)
              ? "started"
              : "start failed";
  }
  notify_loaded(plugins, status);
  (void)pl::save_status(kPluginLoaderRoot, title_id, status);
}

void load_plugins_ini_early(Runtime &current, pid_t pid,
                            std::string_view title_id,
                            const backend::AutoloadPlan &plan) {
  if (!plan.modules.empty())
    (void)load_early_entries(current, pid, title_id, plan.modules);
  for (const std::string &path : plan.elfs) {
    char key[ANIKETOS_PAYLOAD_IDENTITY_SIZE];
    if (!aniketos_payload_identity_from_path(path.c_str(), key, sizeof(key)))
      continue;
    if (aniketos_payload_running(key)) continue;
    const std::string file_name = file_name_of(path);
    (void)aniketos_payload_load_with_key(path.c_str(), file_name.c_str(), key);
  }
}

std::vector<pl::Plugin> enabled_folder_plugins(const std::string &title) {
  const pl::Config config = pl::load_config(kPluginLoaderRoot, title);
  if (!config.load_on_startup) return {};
  std::vector<pl::Plugin> plugins = pl::list(kPluginLoaderRoot, title, config);
  std::erase_if(plugins,
                [](const pl::Plugin &plugin) { return !plugin.enabled; });
  return plugins;
}

void run_early_load(pid_t pid, const std::string &title) {
  if (pid <= 1 || title.empty()) return;
  (void)mount_data_now(title);
  if (g_settings.snapshot().mounts_external) (void)mount_drives_now(title);

  Runtime &current = runtime();
  std::vector<sprx::SprxManifestEntry> catalog_entries;
  {
    std::lock_guard<std::mutex> lock(current.mutex);
    reload_catalog_locked(current);
    const sprx::SprxCatalog catalog = current.manager.catalog();
    const auto order = catalog.startup_order(title);
    catalog_entries.reserve(order.size());
    for (const sprx::SprxManifestEntry *entry : order)
      catalog_entries.push_back(*entry);
  }

  const std::vector<pl::Plugin> folder_plugins = enabled_folder_plugins(title);
  const backend::AutoloadPlan plan = backend::plan_autoload_plugins(title);
  if (catalog_entries.empty() && folder_plugins.empty() &&
      plan.modules.empty() && plan.elfs.empty())
    return;

  std::vector<std::string> watch_paths;
  watch_paths.reserve(catalog_entries.size() + folder_plugins.size());
  for (const sprx::SprxManifestEntry &entry : catalog_entries)
    watch_paths.push_back(entry.path);
  for (const pl::Plugin &plugin : folder_plugins)
    watch_paths.push_back(plugin.path);
  if (backend::plugins_ini_uses_aniketos_rules()) {
    for (const backend::plugin_binding &binding : backend::plugin_bindings())
      if (backend::plugin_auto(&binding, title))
        watch_paths.push_back(binding.path);
  }
  if (!backend::restart_guard_allows(title, watch_paths)) return;

  std::lock_guard<std::mutex> injection_lock(inject_mutex());
  backend::EarlyEntryHold hold;
  std::string error;
  if (!hold.intercept(pid, title, error)) {
    report_entry_failure(title, error);
    return;
  }
  if (!catalog_entries.empty())
    (void)load_early_entries(current, pid, title, catalog_entries);
  if (!folder_plugins.empty())
    load_folder_early(current, pid, title, folder_plugins);
  load_plugins_ini_early(current, pid, title, plan);

  std::string resume_error;
  if (!hold.resume(resume_error)) {
    report_entry_failure(title, resume_error);
    return;
  }
  backend::restart_guard_note_loaded(title);
}

struct EarlyJob {
  pid_t pid = -1;
  std::string title_id;
};

std::mutex g_early_jobs_mutex;
std::condition_variable g_early_jobs_ready;
std::deque<EarlyJob> g_early_jobs;
bool g_early_worker_started = false;

void *early_worker_entry(void *) {
  std::unique_lock<std::mutex> lock(g_early_jobs_mutex);
  for (;;) {
    g_early_jobs_ready.wait(lock, [] { return !g_early_jobs.empty(); });
    EarlyJob job = std::move(g_early_jobs.front());
    g_early_jobs.pop_front();
    lock.unlock();
    if (::g_stack_shutting_down.load(std::memory_order_acquire))
      return nullptr;
    run_early_load(job.pid, job.title_id);
    lock.lock();
  }
}

void merge_folder_files(std::vector<sprx::SprxInventoryEntry> &entries) {
  for (const FolderFile &file : folder_files()) {
    const bool known = std::any_of(
        entries.begin(), entries.end(),
        [&](const sprx::SprxInventoryEntry &entry) {
          return entry.id == file.id || entry.path == file.path;
        });
    if (known) continue;
    sprx::SprxInventoryEntry entry;
    entry.id = file.id;
    entry.path = file.path;
    entry.enabled = false;
    entries.push_back(std::move(entry));
  }
}

std::string synthetic_plugins_ini_id(std::string_view file_name) {
  std::string id = "pluginsini-";
  id.reserve(kMaxSyntheticIdLength);
  for (char c : file_name) {
    if (id.size() == kMaxSyntheticIdLength) break;
    const unsigned char byte = static_cast<unsigned char>(c);
    id += (std::isalnum(byte) || c == '-' || c == '_') ? c : '_';
  }
  return id;
}

std::string unique_inventory_id(const std::string &base,
                                std::set<std::string> &known_ids) {
  std::string id = base;
  for (int suffix = 2; !known_ids.insert(id).second; ++suffix)
    id = base + "-" + std::to_string(suffix);
  return id;
}

void append_plugins_ini_entries(std::vector<sprx::SprxInventoryEntry> &entries) {
  if (!backend::plugins_ini_uses_aniketos_rules()) return;
  std::string running_title_id;
  int running_app_id = -1;
  if (get_game_pid() <= 1 ||
      !Get_Running_App_TID(running_title_id, running_app_id))
    running_title_id.clear();

  std::set<std::string> known_ids;
  for (const sprx::SprxInventoryEntry &entry : entries)
    known_ids.insert(entry.id);

  size_t added = 0;
  for (const backend::plugin_binding &binding : backend::plugin_bindings()) {
    if (added >= kMaxInventoryBindings) break;
    std::set<std::string> titles;
    bool all_titles = false;
    for (const backend::plugin_rule &rule : binding.rules) {
      if (!rule.autoload) continue;
      if (rule.title == backend::kPluginEveryTitle)
        all_titles = true;
      else if (titles.size() < kMaxInventoryTitles)
        titles.insert(rule.title);
    }
    if (!all_titles && titles.empty()) continue;

    sprx::SprxInventoryEntry entry;
    entry.id = unique_inventory_id(
        synthetic_plugins_ini_id(file_name_of(binding.path)), known_ids);
    entry.path = binding.path;
    entry.enabled = true;
    entry.auto_start = true;
    entry.source = kPluginsIniPath;
    entry.exact_title_ids.assign(titles.begin(), titles.end());
    if (all_titles) entry.title_id_prefixes = {"CUSA", "PPSA"};
    if (!running_title_id.empty())
      entry.matches_current_target =
          all_titles || titles.contains(running_title_id);
    entries.push_back(std::move(entry));
    ++added;
  }
}

}

void start() {
  ensure_catalog();
  (void)mkdir(kPluginLoaderRoot, 0777);
  const std::string all_folder =
      std::string(kPluginLoaderRoot) + "/" + std::string(pl::kAllFolder);
  (void)mkdir(all_folder.c_str(), 0777);
  backend::init_plugin_backend();
  Runtime &current = runtime();
  std::lock_guard<std::mutex> lock(current.mutex);
  reload_catalog_locked(current);
}

void reconcile() {
  Runtime &current = runtime();
  std::lock_guard<std::mutex> lock(current.mutex);
  reload_catalog_locked(current);
}

std::vector<sprx::SprxInventoryEntry> inventory() {
  Runtime &current = runtime();
  std::lock_guard<std::mutex> lock(current.mutex);
  std::vector<sprx::SprxInventoryEntry> entries = current.manager.inventory();
  merge_folder_files(entries);
  append_plugins_ini_entries(entries);
  for (sprx::SprxInventoryEntry &entry : entries) {
    const auto error = current.load_errors.find(entry.id);
    if (error != current.load_errors.end()) {
      entry.last_error = error->second;
      continue;
    }
    if (entry.source == kPluginsIniPath) {
      const auto raw = current.load_errors.find(file_name_of(entry.path));
      if (raw != current.load_errors.end()) entry.last_error = raw->second;
    }
  }
  return entries;
}

sprx::SprxOperationResult set_enabled(std::string_view id, bool enabled) {
  Runtime &current = runtime();
  std::lock_guard<std::mutex> lock(current.mutex);
  return current.manager.set_enabled(id, enabled);
}

sprx::SprxOperationResult remove(std::string_view id) {
  Runtime &current = runtime();
  std::lock_guard<std::mutex> lock(current.mutex);
  std::string path;
  const sprx::SprxCatalog catalog = current.manager.catalog();
  if (const sprx::SprxManifestEntry *entry = catalog.find(id)) {
    path = entry->path;
    const sprx::SprxOperationResult result = current.manager.remove(id);
    if (!result.success) return result;
  } else {
    for (const FolderFile &file : folder_files()) {
      if (file.id == id) {
        path = file.path;
        break;
      }
    }
    if (path.empty()) return {false, "SPRX plugin is not declared"};
  }
  current.load_errors.erase(std::string(id));
  const std::string folder_prefix = std::string(kFolder) + "/";
  const bool is_direct_folder_child =
      path.starts_with(folder_prefix) &&
      path.find('/', folder_prefix.size()) == std::string::npos;
  if (is_direct_folder_child && unlink(path.c_str()) != 0 && errno != ENOENT)
    return {false, "cannot delete " + path};
  return {true, {}};
}

void on_big_app_started(pid_t pid, uint32_t, std::string_view title_id) {
  if (pid <= 1 || title_id.empty()) return;
  std::unique_lock<std::mutex> lock(g_early_jobs_mutex);
  if (!g_early_worker_started) {
    pthread_t thread{};
    if (pthread_create(&thread, nullptr, early_worker_entry, nullptr) == 0) {
      (void)pthread_detach(thread);
      g_early_worker_started = true;
    }
  }
  if (!g_early_worker_started) {
    lock.unlock();
    report_entry_failure(title_id, "entry worker thread is unavailable");
    return;
  }
  g_early_jobs.push_back({pid, std::string(title_id)});
  lock.unlock();
  g_early_jobs_ready.notify_one();
}

void on_big_app_exited(pid_t, uint32_t, std::string_view) {}

void stop() {
  Runtime &current = runtime();
  std::lock_guard<std::mutex> lock(current.mutex);
  current.manager.stop();
}

}
