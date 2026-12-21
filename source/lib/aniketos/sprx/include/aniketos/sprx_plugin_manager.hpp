#pragma once

#include <aniketos/sprx_catalog.hpp>
#include <aniketos/sprx_loader.hpp>

#include <mutex>
#include <string>
#include <string_view>
#include <vector>

namespace aniketos::sprx {

struct SprxTarget {
  pid_t pid = -1;
  std::string title_id;
};

class ISprxTargetProvider {
public:
  virtual ~ISprxTargetProvider() = default;
  virtual bool current(SprxTarget *out) noexcept = 0;
};

struct SprxPluginResult {
  std::string id;
  LoadResult load;
  bool skipped_dependency = false;
};

struct SprxStartupReport {
  bool catalog_loaded = false;
  std::vector<SprxCatalogIssue> issues;
  std::vector<SprxPluginResult> results;
};

class SprxPluginManager final {
public:
  SprxPluginManager(IRemoteSprxRuntime &runtime,
                    ITargetAccessPolicy &access_policy,
                    ISprxTargetProvider &target_provider) noexcept;

  bool load_catalog(std::string_view path,
                    std::vector<SprxCatalogIssue> *issues = nullptr,
                    std::vector<std::string> imports = {});
  SprxStartupReport start();
  SprxStartupReport reconcile();
  SprxStartupReport load(std::string_view title_id,
                         const std::vector<SprxManifestEntry> &entries);
  std::vector<SprxInventoryEntry> inventory() const;
  SprxOperationResult set_enabled(std::string_view id, bool enabled);
  SprxOperationResult remove(std::string_view id);
  SprxOperationResult put(SprxManifestEntry entry);
  void stop() noexcept;

  SprxCatalog catalog() const { return catalog_store_.snapshot(); }

private:
  SprxStartupReport start_locked();
  void load_locked(const SprxTarget &target,
                   const std::vector<const SprxManifestEntry *> &order,
                   SprxStartupReport &report);

  IRemoteSprxRuntime &runtime_;
  ITargetAccessPolicy &access_policy_;
  ISprxTargetProvider &target_provider_;
  SprxCatalogStore catalog_store_;
  mutable std::mutex mutex_;
};

}
