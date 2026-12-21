#include "cheats/sync/i_cheat_catalog.hpp"

#include <cstddef>

namespace aniketos::cheats::sync {
namespace {

class HenCheatsCollection final : public ICheatCatalog {
public:
  const char *id() const override { return "hen-cheats-collection"; }
  const char *defaultBranch() const override { return "master"; }

  const char *slugFor(CheatMirrorId mirror) const override {
    if (mirror == CheatMirrorId::Cnb) {
      return "PS5-xiexiyu/CN-Cheats-Collection";
    }
    return "TeeKay87/HEN-Cheats-Collection";
  }

  const char *const *flattenRoots(size_t *count) const override {
    static const char *const kRoots[] = {"cheats"};
    if (count != nullptr) {
      *count = 1;
    }
    return kRoots;
  }
};

}

const ICheatCatalog &hen_cheats_collection() {
  static const HenCheatsCollection kInstance;
  return kInstance;
}

}
