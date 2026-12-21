#include "cheats/sync/cheat_catalog_registry.hpp"

#include <cstring>

namespace aniketos::cheats::sync {

const ICheatCatalog &hen_cheats_collection();

const ICheatCatalog &CheatCatalogRegistry::primary() {
  return hen_cheats_collection();
}

const ICheatCatalog *CheatCatalogRegistry::find(const char *id) {
  const ICheatCatalog &catalog = primary();
  if (id == nullptr || id[0] == '\0') {
    return &catalog;
  }
  if (std::strcmp(id, catalog.id()) == 0) {
    return &catalog;
  }
  return nullptr;
}

}
