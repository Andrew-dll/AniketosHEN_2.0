/* Copyright (C) 2026 OnionHEN / LightningMods */

#pragma once

#include <cstddef>
#include <cstdint>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

namespace aniketos::sprx {

struct SprxManifestEntry {
  std::string id;
  std::string path;
  std::vector<std::string> exact_title_ids;
  std::vector<std::string> title_id_prefixes;
  bool enabled = true;
  bool auto_start = false;
  int32_t priority = 0;
  std::vector<std::string> dependencies;
  std::string source;
};

struct SprxCatalogIssue {
  size_t line = 0;
  std::string plugin_id;
  std::string message;
};

struct SprxOperationResult {
  bool success = false;
  std::string error;

  explicit operator bool() const { return success; }
};

struct SprxInventoryEntry {
  std::string id;
  std::string path;
  bool enabled = true;
  bool auto_start = false;
  int32_t priority = 0;
  bool matches_current_target = false;
  bool loaded_for_current_target = false;
  std::string source;
  std::vector<std::string> exact_title_ids;
  std::vector<std::string> title_id_prefixes;
  std::string last_error;
};

class SprxCatalog final {
public:
  bool parse(std::string_view text,
             std::vector<SprxCatalogIssue> *issues = nullptr);
  bool load_file(std::string_view path,
                 std::vector<SprxCatalogIssue> *issues = nullptr);

  const std::vector<SprxManifestEntry> &entries() const noexcept {
    return entries_;
  }

  const SprxManifestEntry *find(std::string_view id) const noexcept;

  size_t import_plugins_ini(std::string_view text, std::string_view source,
                            std::vector<SprxCatalogIssue> *issues = nullptr);

  bool set_enabled(std::string_view id, bool enabled) noexcept;
  bool remove(std::string_view id) noexcept;
  void put(SprxManifestEntry entry);
  std::string serialize() const;

  bool matches(const SprxManifestEntry &entry,
               std::string_view title_id) const noexcept;

  std::vector<const SprxManifestEntry *>
  startup_order(std::string_view title_id,
                std::vector<SprxCatalogIssue> *issues = nullptr) const;

private:
  std::vector<SprxManifestEntry> entries_;
};

std::string plugin_id_for_file(std::string_view file_name);

class SprxCatalogStore final {
public:
  bool load(std::string_view path,
            std::vector<SprxCatalogIssue> *issues = nullptr,
            std::vector<std::string> imports = {});
  bool reload(std::vector<SprxCatalogIssue> *issues = nullptr);

  std::vector<SprxInventoryEntry> inventory() const;
  SprxCatalog snapshot() const;
  SprxOperationResult set_enabled(std::string_view id, bool enabled);
  SprxOperationResult remove(std::string_view id);
  SprxOperationResult put(SprxManifestEntry entry);

  std::string path() const;
  bool loaded() const;

private:
  SprxOperationResult persist_locked();
  bool load_locked(std::vector<SprxCatalogIssue> *issues);

  mutable std::mutex mutex_;
  SprxCatalog catalog_;
  std::string path_;
  std::vector<std::string> imports_;
  bool loaded_ = false;
};

}
