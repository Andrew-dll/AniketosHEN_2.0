#pragma once

#include <aniketos/distribution.h>
#include <aniketos/kbm_profile.hpp>

#include <stddef.h>

#include <string>
#include <vector>

namespace aniketos::kbm {

inline constexpr const char *kStoreRoot = ANIKETOS_DIST_DATA_ROOT "/kbm";
inline constexpr const char *kStoreRootUser =
    ANIKETOS_DIST_USER_DATA_ROOT "/kbm";
constexpr size_t kMaxProfileFileSize = 1024 * 1024;

struct Settings {
  bool enabled = false;
  Input suspend_key = kDefaultSuspendKey;
};

bool ProfileFromJson(const char *text, size_t length, Profile *out,
                     Warnings *warnings = nullptr,
                     std::string *error = nullptr);
std::string ProfileToJson(const Profile &profile);
bool SettingsFromJson(const char *text, size_t length, Settings *out,
                      Warnings *warnings = nullptr);
std::string SettingsToJson(const Settings &settings);

bool IsValidTitleId(const std::string &title_id);
std::string TitleProfilePath(const std::string &root,
                             const std::string &title_id);
std::string DefaultProfilePath(const std::string &root);

bool LoadProfile(const std::string &path, Profile *out,
                 Warnings *warnings = nullptr, std::string *error = nullptr);
bool SaveProfile(const std::string &path, const Profile &profile);
bool DeleteProfile(const std::string &path);

Profile ResolveProfile(const std::string &root, const std::string &title_id,
                       Warnings *warnings = nullptr);
bool TitleEnabled(const std::string &root, const std::string &title_id);

std::vector<std::string> ListTitleProfiles(const std::string &root);

Settings LoadSettings(const std::string &root, Warnings *warnings = nullptr);
bool SaveSettings(const std::string &root, const Settings &settings);

}
