#include "cheats/i_cheat_parser.hpp"

#include <cctype>
#include <cstdlib>
#include <string>

#include "cheats/cheat_engine_internal.h"
#include "cheats/runtime.h"

namespace aniketos::cheats {

std::unique_ptr<ICheatParser> makeJsonCheatParser();
std::unique_ptr<ICheatParser> makeXmlCheatParser();
std::unique_ptr<ICheatParser> makeMc4CheatParser();
std::unique_ptr<ICheatParser> makeShnExtCheatParser();

namespace {

std::string normalizeFormat(std::string format) {
  const size_t start = format.find_first_not_of('.');
  if (start == std::string::npos) {
    return {};
  }
  format.erase(0, start);
  for (char &ch : format) {
    ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
  }
  return format;
}

}

std::unique_ptr<ICheatParser>
CheatParserFactory::createByFormat(const std::string &format) {
  const std::string normalized = normalizeFormat(format);
  if (normalized == "shn") {
    return makeXmlCheatParser();
  }
  if (normalized == "mc4") {
    return makeMc4CheatParser();
  }
  if (normalized == "shnext") {
    return makeShnExtCheatParser();
  }
  return makeJsonCheatParser();
}

std::unique_ptr<ICheatParser>
CheatParserFactory::createByPath(const std::string &path) {
  char format[16];
  if (!aniketos_cheat_match_ext(path.c_str(), format, sizeof(format))) {
    return createByFormat({});
  }
  return createByFormat(format);
}

int CheatParserFactory::loadBuffer(const std::string &format,
                                   const uint8_t *data, size_t size,
                                   aniketos_cheat_file_t &out) {
  aniketos_cheat_file_clear(&out);
  if (data == nullptr || size == 0) {
    return -1;
  }
  const auto parser = createByFormat(format);
  const int result = parser->parse(data, size, out);
  if (result < 0) {
    aniketos_cheat_file_clear(&out);
  }
  return result;
}

int CheatParserFactory::loadFile(const std::string &path,
                                 aniketos_cheat_file_t &out) {
  aniketos_cheat_file_clear(&out);
  if (path.empty()) {
    return -1;
  }

  long size = 0;
  char *buffer = aniketos_cheat_load_file_buffer(path.c_str(), &size);
  if (buffer == nullptr || size <= 0) {
    free(buffer);
    return -1;
  }

  const auto parser = createByPath(path);
  const int result = parser->parse(
      reinterpret_cast<const uint8_t *>(buffer), static_cast<size_t>(size),
      out);
  aniketos_cheat_secure_zero(buffer, static_cast<size_t>(size));
  free(buffer);
  if (result < 0) {
    aniketos_cheat_file_clear(&out);
  }
  return result;
}

}
