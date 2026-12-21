#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace remote_saves {

constexpr const char *kManifest = "aniketos-save.json";
constexpr size_t kMaxManifest = 64 * 1024;
constexpr size_t kMaxEntries = 512;
constexpr uint64_t kMaxFile = 4ull << 30;
constexpr uint64_t kMaxTotal = 8ull << 30;
constexpr uint64_t kFreeMargin = 256ull << 20;

inline bool valid_user(std::string_view user) {
  if (user.size() != 8)
    return false;
  for (char c : user)
    if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f')))
      return false;
  return true;
}

inline bool valid_stamp(std::string_view stamp) {
  constexpr std::string_view kShape = "dddd-dd-dd_dddddd";
  if (stamp.size() < kShape.size())
    return false;
  for (size_t i = 0; i < kShape.size(); ++i)
    if (kShape[i] == 'd' ? !(stamp[i] >= '0' && stamp[i] <= '9') : stamp[i] != kShape[i])
      return false;
  const std::string_view suffix = stamp.substr(kShape.size());
  return suffix.empty() || suffix == "-auto" || suffix == "-upload";
}

inline std::string make_stamp(time_t timestamp, const char *suffix = "") {
  struct tm utc {};
  if (!gmtime_r(&timestamp, &utc))
    return {};
  const int year = utc.tm_year + 1900;
  if (year < 0 || year > 9999)
    return {};
  char output[40];
  std::snprintf(output, sizeof(output), "%04d-%02d-%02d_%02d%02d%02d%s",
                year, utc.tm_mon + 1, utc.tm_mday, utc.tm_hour, utc.tm_min,
                utc.tm_sec, suffix);
  return output;
}

inline bool valid_slot(std::string_view slot) {
  if (slot.empty() || slot.size() > 32)
    return false;
  for (char c : slot)
    if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
          c == '_' || c == '-'))
      return false;
  return true;
}

enum class Kind { None, Image, Key };

inline Kind file_kind(std::string_view name, bool ps4, std::string *slot = nullptr) {
  if (name.substr(0, 6) == "sdimg_") {
    const std::string_view slot_name = name.substr(6);
    if (valid_slot(slot_name)) {
      if (slot)
        *slot = std::string(slot_name);
      return Kind::Image;
    }
  }
  if (ps4 && name.size() > 4 && name.substr(name.size() - 4) == ".bin") {
    const std::string_view slot_name = name.substr(0, name.size() - 4);
    if (valid_slot(slot_name)) {
      if (slot)
        *slot = std::string(slot_name);
      return Kind::Key;
    }
  }
  return Kind::None;
}

inline bool backup_copy(std::string_view slot) { return slot.substr(0, 7) == "sce_bu_"; }

struct Entry {
  std::string name;
  uint64_t size = 0;
  bool dir = false, link = false, encrypted = false, supported = true;
};

struct Plan {
  std::string error;
  std::vector<size_t> files;
  std::vector<std::string> names;
  long manifest = -1;
  bool ps4 = false;
  uint64_t total = 0;
};

inline bool junk(std::string_view name) {
  if (name.substr(0, 9) == "__MACOSX/")
    return true;
  const size_t slash = name.rfind('/');
  const std::string_view base =
      slash == std::string_view::npos ? name : name.substr(slash + 1);
  return base == ".DS_Store" || base == "Thumbs.db" || base == "desktop.ini";
}

inline Plan plan_zip(const std::vector<Entry> &entries, const std::string &title,
                     bool ps4_target) {
  Plan plan;
  const std::string folder = title + "/";
  if (entries.empty() || entries.size() > kMaxEntries) {
    plan.error = "The zip is empty or holds too many files.";
    return plan;
  }
  bool ps4 = ps4_target;
  for (const Entry &entry : entries) {
    if (entry.dir || entry.name.size() <= folder.size() ||
        entry.name.compare(0, folder.size(), folder) != 0)
      continue;
    if (file_kind(std::string_view(entry.name).substr(folder.size()), true) == Kind::Key)
      ps4 = true;
  }
  if (ps4 && !ps4_target) {
    plan.error = "This is a PS4 save (it has .bin keys), but the game's saves are PS5 ones.";
    return plan;
  }
  plan.ps4 = ps4;
  std::set<std::string> seen, images, keys;
  for (size_t index = 0; index < entries.size(); ++index) {
    const Entry &entry = entries[index];
    if (junk(entry.name))
      continue;
    if (entry.dir) {
      if (entry.name != folder) {
        plan.error = "Unexpected folder in the zip: " + entry.name;
        return plan;
      }
      if (entry.link || entry.encrypted || !entry.supported) {
        plan.error = "Linked, encrypted or unsupported entry: " + entry.name;
        return plan;
      }
      continue;
    }
    if (entry.name == kManifest) {
      if (plan.manifest >= 0 || entry.size > kMaxManifest || entry.link || entry.encrypted ||
          !entry.supported) {
        plan.error = "The zip's aniketos-save.json is not a valid one.";
        return plan;
      }
      plan.manifest = static_cast<long>(index);
      continue;
    }
    if (entry.name.size() <= folder.size() ||
        entry.name.compare(0, folder.size(), folder) != 0) {
      plan.error = "Everything must be inside the " + folder + " folder: " + entry.name;
      return plan;
    }
    const std::string base = entry.name.substr(folder.size());
    std::string slot;
    const Kind kind = file_kind(base, ps4, &slot);
    if (kind == Kind::None) {
      plan.error = "Not a save file: " + entry.name;
      return plan;
    }
    if (entry.link || entry.encrypted || !entry.supported) {
      plan.error = "Linked, encrypted or unsupported entry: " + entry.name;
      return plan;
    }
    if (entry.size > kMaxFile || plan.total + entry.size > kMaxTotal) {
      plan.error = "The save is too big.";
      return plan;
    }
    if (!seen.insert(base).second) {
      plan.error = "The zip names a file twice: " + entry.name;
      return plan;
    }
    (kind == Kind::Image ? images : keys).insert(slot);
    plan.total += entry.size;
    plan.files.push_back(index);
    plan.names.push_back(base);
  }
  if (images.empty()) {
    plan.error = "The zip holds no save image (sdimg_...) in " + folder;
    return plan;
  }
  if (ps4 && images != keys) {
    plan.error = "Each PS4 save image needs its .bin key and the other way round.";
    return plan;
  }
  return plan;
}

inline std::string restore_refusal(const std::string &backup_user,
                                   const std::string &backup_console, const std::string &user,
                                   const std::string &console, bool force) {
  if (!backup_console.empty() && !console.empty() && backup_console != console)
    return "other_console";
  if (!backup_user.empty() && backup_user != user)
    return "other_user";
  if ((backup_console.empty() || backup_user.empty() || console.empty()) && !force)
    return "unverified";
  return "";
}

}
