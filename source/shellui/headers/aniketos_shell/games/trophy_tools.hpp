#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace TrophyTools {

constexpr const char kUnlockAllUri[] = "OnionHEN?TrophyUnlockAll";

void Tick();
void RequestUnlockAll(const std::string &title_id);
void HandleScriptMessage(const std::string &message);

const char *InjectedScript();
std::string ScriptConfig();

struct Counts {
  int platinum = 0, gold = 0, silver = 0, bronze = 0;
  int all() const { return platinum + gold + silver + bronze; }
};

struct SetInfo {
  std::string id;
  bool ps5 = true;
  std::string name;
  Counts total, earned;
  uint64_t updated = 0;
};

struct TrophyInfo {
  int id = 0, grade = 0, group = 0;
  bool hidden = false, unlocked = false;
  uint64_t unlocked_at = 0;
  std::string name, description;
};

enum class Status { Ok, NoUser, Unsupported, NotFound, Failed };

Status ListSets(std::vector<SetInfo> *sets);
Status ReadSet(const std::string &id, SetInfo *set,
               std::vector<TrophyInfo> *trophies);
Status ReadIcon(const std::string &id, int trophy, std::string *png);

struct UnlockResult {
  int trophy = -1;
  int error = 0;
  bool already = false;
};

using UnlockListener = void (*)(uint32_t job, const SetInfo &set,
                                const std::vector<UnlockResult> &results,
                                size_t total, bool finished);

Status RequestUnlock(uint32_t job, const std::string &id,
                     std::vector<int> trophies, UnlockListener listener,
                     bool unlock = true);

struct TitleProgress {
  SetInfo set;
  std::string last_name;
  uint64_t last_at = 0;
};

Status ReadProgress(const std::string &title_id, TitleProgress *progress);

}
