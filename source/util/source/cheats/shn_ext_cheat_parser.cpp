#include "cheats/i_cheat_parser.hpp"

#include "cheats/cheat_engine_internal.h"

namespace aniketos::cheats {

class ShnExtCheatParser final : public ICheatParser {
public:
  const char *name() const override { return "ShnExt"; }

  int parse(const uint8_t *data, size_t size,
            aniketos_cheat_file_t &out) override {
    if (data == nullptr || size == 0) {
      return -1;
    }
    return aniketos_cheat_parse_shnext_buffer(
        reinterpret_cast<const char *>(data), size, &out);
  }
};

std::unique_ptr<ICheatParser> makeShnExtCheatParser() {
  return std::make_unique<ShnExtCheatParser>();
}

}
