#include <aniketos/sprx_plugin_manager.hpp>

#include <cstdlib>
#include <limits.h>
#include <mutex>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace aniketos::sprx {
namespace {

std::string_view basename_of(std::string_view path) noexcept {
  const size_t slash = path.find_last_of('/');
  return slash == std::string_view::npos ? path : path.substr(slash + 1);
}

std::string canonical_module_name(std::string_view path) {
  const std::string input(path);
  char resolved[PATH_MAX] = {};
  if (!realpath(input.c_str(), resolved))
    return std::string(basename_of(input));
  return std::string(basename_of(resolved));
}

bool module_loaded_in_target(IRemoteSprxRuntime &runtime,
                             const SprxTarget &target,
                             std::string_view path) {
  const std::string module_name = canonical_module_name(path);
  if (module_name.empty())
    return false;
  ModuleInfo module;
  return runtime.find_loaded(target.pid, module_name, &module);
}

}

SprxPluginManager::SprxPluginManager(IRemoteSprxRuntime &runtime,
                                     ITargetAccessPolicy &access_policy,
                                     ISprxTargetProvider &target_provider) noexcept
    : runtime_(runtime),
      access_policy_(access_policy),
      target_provider_(target_provider) {}

bool SprxPluginManager::load_catalog(std::string_view path,
                                     std::vector<SprxCatalogIssue> *issues,
                                     std::vector<std::string> imports) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (issues)
    issues->clear();
  return catalog_store_.load(path, issues, std::move(imports));
}

SprxStartupReport SprxPluginManager::start() {
  std::lock_guard<std::mutex> lock(mutex_);
  return start_locked();
}

SprxStartupReport SprxPluginManager::reconcile() {
  std::lock_guard<std::mutex> lock(mutex_);
  SprxStartupReport report;
  if (!catalog_store_.path().empty()) {
    if (!catalog_store_.reload(&report.issues))
      return report;
  }
  SprxStartupReport started = start_locked();
  report.catalog_loaded = started.catalog_loaded;
  report.issues.insert(report.issues.end(), started.issues.begin(),
                       started.issues.end());
  report.results = std::move(started.results);
  return report;
}

SprxStartupReport SprxPluginManager::start_locked() {
  SprxStartupReport report;
  report.catalog_loaded = catalog_store_.loaded();
  if (!report.catalog_loaded)
    return report;

  SprxTarget target;
  if (!target_provider_.current(&target))
    return report;

  const SprxCatalog catalog = catalog_store_.snapshot();
  std::vector<SprxCatalogIssue> order_issues;
  const auto order = catalog.startup_order(target.title_id, &order_issues);
  report.issues.insert(report.issues.end(), order_issues.begin(),
                       order_issues.end());
  load_locked(target, order, report);
  return report;
}

SprxStartupReport SprxPluginManager::load(
    std::string_view title_id,
    const std::vector<SprxManifestEntry> &entries) {
  std::lock_guard<std::mutex> lock(mutex_);
  SprxStartupReport report;
  report.catalog_loaded = true;
  SprxTarget target;
  if (entries.empty() || !target_provider_.current(&target) ||
      target.title_id != title_id)
    return report;
  std::vector<const SprxManifestEntry *> order;
  order.reserve(entries.size());
  for (const SprxManifestEntry &entry : entries)
    order.push_back(&entry);
  load_locked(target, order, report);
  return report;
}

void SprxPluginManager::load_locked(
    const SprxTarget &target,
    const std::vector<const SprxManifestEntry *> &order,
    SprxStartupReport &report) {
  if (order.empty())
    return;
  TitleIdAllowlist allowlist;
  if (!allowlist.add_exact(target.title_id)) {
    report.issues.push_back({0, {}, "invalid current target Title ID"});
    return;
  }
  SprxLoader loader(runtime_, access_policy_, allowlist);
  std::set<std::string> failed_ids;
  for (const SprxManifestEntry *entry : order) {
    SprxPluginResult plugin;
    plugin.id = entry->id;
    for (const std::string &dependency : entry->dependencies) {
      if (failed_ids.contains(dependency)) {
        plugin.skipped_dependency = true;
        break;
      }
    }
    if (plugin.skipped_dependency) {
      failed_ids.insert(entry->id);
    } else {
      LoadRequest request;
      request.pid = target.pid;
      request.title_id = target.title_id;
      request.path = entry->path;
      request.options.call_plugin_load = true;
      plugin.load = loader.load(request);
      if (!plugin.load.succeeded())
        failed_ids.insert(entry->id);
    }
    report.results.push_back(std::move(plugin));
  }
}

std::vector<SprxInventoryEntry> SprxPluginManager::inventory() const {
  std::lock_guard<std::mutex> lock(mutex_);
  std::vector<SprxInventoryEntry> entries = catalog_store_.inventory();
  const SprxCatalog catalog = catalog_store_.snapshot();
  SprxTarget target;
  if (!target_provider_.current(&target))
    return entries;
  for (SprxInventoryEntry &item : entries) {
    const SprxManifestEntry *entry = catalog.find(item.id);
    if (!entry || !catalog.matches(*entry, target.title_id))
      continue;
    item.matches_current_target = true;
    item.loaded_for_current_target =
        module_loaded_in_target(runtime_, target, item.path);
  }
  return entries;
}

SprxOperationResult SprxPluginManager::set_enabled(std::string_view id,
                                                    bool enabled) {
  std::lock_guard<std::mutex> lock(mutex_);
  return catalog_store_.set_enabled(id, enabled);
}

SprxOperationResult SprxPluginManager::remove(std::string_view id) {
  std::lock_guard<std::mutex> lock(mutex_);
  const SprxCatalog catalog = catalog_store_.snapshot();
  const SprxManifestEntry *entry = catalog.find(id);
  if (!entry)
    return {false, "SPRX plugin is not declared"};
  SprxTarget target;
  if (target_provider_.current(&target) &&
      catalog.matches(*entry, target.title_id) &&
      module_loaded_in_target(runtime_, target, entry->path))
    return {false, "SPRX plugin is loaded in the current game"};
  return catalog_store_.remove(id);
}

SprxOperationResult SprxPluginManager::put(SprxManifestEntry entry) {
  std::lock_guard<std::mutex> lock(mutex_);
  return catalog_store_.put(std::move(entry));
}

void SprxPluginManager::stop() noexcept {}

}
