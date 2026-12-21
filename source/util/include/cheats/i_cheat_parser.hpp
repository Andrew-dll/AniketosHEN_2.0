#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>

#include "cheats/cheat_engine.h"

namespace aniketos::cheats {

class ICheatParser {
public:
  virtual ~ICheatParser() = default;

  virtual int parse(const uint8_t *data, size_t size,
                    aniketos_cheat_file_t &out) = 0;

  virtual const char *name() const = 0;
};

class CheatParserFactory {
public:
  static std::unique_ptr<ICheatParser>
  createByFormat(const std::string &format);

  static std::unique_ptr<ICheatParser>
  createByPath(const std::string &path);

  static int loadFile(const std::string &path, aniketos_cheat_file_t &out);
  static int loadBuffer(const std::string &format, const uint8_t *data,
                        size_t size, aniketos_cheat_file_t &out);
};

}
