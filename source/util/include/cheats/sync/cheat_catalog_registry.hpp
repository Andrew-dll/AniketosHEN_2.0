#pragma once

#include "cheats/sync/i_cheat_catalog.hpp"

namespace aniketos::cheats::sync {

class CheatCatalogRegistry {
public:
  static const ICheatCatalog &primary();
  static const ICheatCatalog *find(const char *id);
};

}
