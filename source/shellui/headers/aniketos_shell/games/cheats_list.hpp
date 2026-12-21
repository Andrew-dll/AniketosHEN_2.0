#pragma once

#include <cstddef>
#include <string>
#include <vector>

namespace AniketosShell::CheatsList {

struct Cheat {
  std::string key;
  std::string name;
  bool enabled = false;
};

struct Group {
  std::string label;
  std::vector<Cheat> cheats;
};

struct List {
  std::string session_id;
  std::string game;
  std::string authors;
  std::vector<Group> groups;
};

struct ToggleRequest {
  std::string session_id;
  std::string key;
  bool enabled = false;
  std::size_t group = 0;
  std::size_t index = 0;
};

enum class JobKind { Fetch, Toggle };

struct JobResult {
  JobKind kind = JobKind::Fetch;
  bool ok = false;
  List list;
  std::string session_id;
  std::string reply;
  std::size_t group = 0;
  std::size_t index = 0;
  bool enabled = false;
};

bool StartFetch();
bool StartToggle(const ToggleRequest &request);
bool TakeResult(JobResult &out);

}
