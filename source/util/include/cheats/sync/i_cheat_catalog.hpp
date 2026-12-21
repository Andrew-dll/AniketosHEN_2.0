#pragma once

#include "cheats/sync/types.hpp"

#include <cstddef>

namespace aniketos::cheats::sync {

class ICheatCatalog {
public:
  virtual ~ICheatCatalog() = default;

  virtual const char *id() const = 0;
  virtual const char *defaultBranch() const = 0;
  virtual const char *slugFor(CheatMirrorId mirror) const = 0;
  virtual const char *const *flattenRoots(size_t *count) const = 0;
};

}
