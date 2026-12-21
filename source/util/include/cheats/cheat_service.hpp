#pragma once

#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "cheats/cheat_applier.hpp"
#include "cheats/cheat_engine.h"
#include "cheats/cheat_repository.hpp"
#include "cheats/cheat_types.hpp"
#include "cheats/runtime.h"

namespace aniketos::cheats {

struct LoadedCheatFile {
  std::string path;
  FileSignature signature;
  aniketos_cheat_filename_t filename{};
  aniketos_cheat_file_t file{};

  LoadedCheatFile() { file.master_code_id = -1; }
  ~LoadedCheatFile() { aniketos_cheat_file_clear(&file); }
  LoadedCheatFile(const LoadedCheatFile &) = delete;
  LoadedCheatFile &operator=(const LoadedCheatFile &) = delete;
};

class CheatService {
public:
  static CheatService &instance();

  void ensureDir();
  int exportList(const CheatRequest &request, const std::string &out_path);
  int exportListJson(const CheatRequest &request, std::string &json);

  int toggle(const std::string &session_id, const std::string &cheat_key,
             bool enabled, std::string &status);

  CheatService(const CheatService &) = delete;
  CheatService &operator=(const CheatService &) = delete;

private:
  struct RuntimeState {
    GameKey game;
    ProcessIdentity process;
    std::string session_id;
    game_context_t context{};
    std::vector<std::unique_ptr<LoadedCheatFile>> files;
    CheatApplier applier;
  };

  CheatService();
  ~CheatService();

  int writeListJson(const CheatListMetadata &metadata,
                    const std::vector<std::unique_ptr<LoadedCheatFile>> &files,
                    std::string &body) const;
  int ensureRuntimeLocked(const CheatRequest &request);
  bool disableRuntimeLocked(const char *reason);
  void clearRuntimeLocked();

  mutable std::mutex mu_;
  std::unique_ptr<RuntimeState> runtime_;
  uint64_t next_session_id_ = 1;
};

}
