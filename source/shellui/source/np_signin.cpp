/* Offline NP sign-in support for HEN account activation.
 * Based on np-fake-signin v1.4 by earthonion (PS5 path).
 */

#include "../headers/np_signin.hpp"
#include "../headers/np_signin_data.hpp"

#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

extern "C" int sceSystemServiceParamGetInt(int param_id, int* value);
extern "C" int sceRegMgrSetInt(int key, int value);
extern "C" int sceRegMgrSetStr(int key, const char* value, size_t size);

namespace {

constexpr int kRegKeyEmail = 125830656;
constexpr int kRegKeyNpEnv = 125874183;
constexpr int kRegKeyOnlineId = 125874188;
constexpr int kRegKeyCountry = 125874190;
constexpr int kRegKeyLanguage = 125874191;
constexpr int kRegKeyLocale = 125874192;
constexpr int kRegKeyFlag1 = 125830144;
constexpr int kRegKeyFlag2 = 125831168;
constexpr int kRegKeyFlag3 = 125831424;
constexpr int kRegKeyFlag5C = 125832960;
constexpr int kRegKeyField1F4 = 125874194;
constexpr int kRegKeySigninFlag = 125874185;
constexpr int kRegKeyField1FC = 125874186;
constexpr int kRegKeyNp0A4 = 125830912;
constexpr int kRegKeyNp0B4 = 125831936;
constexpr int kRegKeyNp0D0 = 125832704;
constexpr int kRegKeyNp0D4 = 125882625;
constexpr int kRegKeyNp0DC = 125854723;
constexpr int kRegKeyNp0F4 = 125833216;
constexpr int kRegKeyExt1100 = 125874189;
constexpr int kRegKeyExt1141 = 125874193;
constexpr int kRegKeyExt114C = 125874195;

void PatchStr(unsigned char* buf, size_t offset, const char* str, size_t max_len) {
  memset(&buf[offset], 0, max_len);
  const size_t len = str ? strlen(str) : 0;
  const size_t copy_len = len < max_len - 1 ? len : max_len - 1;
  if (copy_len)
    memcpy(&buf[offset], str, copy_len);
}

int ReadInt(const unsigned char* cfg, size_t offset) {
  int value = 0;
  memcpy(&value, &cfg[offset], sizeof(value));
  return value;
}

void WriteRegistryState(int slot_offset, const unsigned char* cfg) {
  if (cfg[0x108] != 0)
    sceRegMgrSetStr(kRegKeyEmail + slot_offset,
                    reinterpret_cast<const char*>(&cfg[0x108]), 65);
  sceRegMgrSetStr(kRegKeyOnlineId + slot_offset,
                  reinterpret_cast<const char*>(&cfg[0x1AD]), 17);
  sceRegMgrSetStr(kRegKeyNpEnv + slot_offset,
                  reinterpret_cast<const char*>(&cfg[0x177]), 17);
  sceRegMgrSetStr(kRegKeyCountry + slot_offset,
                  reinterpret_cast<const char*>(&cfg[0x1BE]), 3);
  sceRegMgrSetStr(kRegKeyLanguage + slot_offset,
                  reinterpret_cast<const char*>(&cfg[0x1C1]), 6);
  sceRegMgrSetStr(kRegKeyLocale + slot_offset,
                  reinterpret_cast<const char*>(&cfg[0x1C7]), 36);

  sceRegMgrSetInt(kRegKeyFlag1 + slot_offset, ReadInt(cfg, 0x48));
  sceRegMgrSetInt(kRegKeyFlag3 + slot_offset, ReadInt(cfg, 0x4C));
  sceRegMgrSetInt(kRegKeyFlag2 + slot_offset, ReadInt(cfg, 0x50));
  sceRegMgrSetInt(kRegKeyFlag5C + slot_offset, ReadInt(cfg, 0x5C));
  sceRegMgrSetInt(kRegKeyField1F4 + slot_offset, ReadInt(cfg, 0x1F4));
  sceRegMgrSetInt(kRegKeySigninFlag + slot_offset, ReadInt(cfg, 0x1F8));
  sceRegMgrSetInt(kRegKeyField1FC + slot_offset, ReadInt(cfg, 0x1FC));
  sceRegMgrSetInt(kRegKeyNp0A4 + slot_offset, ReadInt(cfg, 0xA4));
  sceRegMgrSetInt(kRegKeyNp0B4 + slot_offset, ReadInt(cfg, 0xB4));
  sceRegMgrSetInt(kRegKeyNp0D0 + slot_offset, ReadInt(cfg, 0xD0));
  sceRegMgrSetInt(kRegKeyNp0D4 + slot_offset, ReadInt(cfg, 0xD4));
  sceRegMgrSetInt(kRegKeyNp0DC + slot_offset, ReadInt(cfg, 0xDC));
  sceRegMgrSetInt(kRegKeyNp0F4 + slot_offset, ReadInt(cfg, 0xF4));

  if (cfg[0x1100] != 0)
    sceRegMgrSetStr(kRegKeyExt1100 + slot_offset,
                    reinterpret_cast<const char*>(&cfg[0x1100]), 65);
  if (cfg[0x1141] != 0)
    sceRegMgrSetStr(kRegKeyExt1141 + slot_offset,
                    reinterpret_cast<const char*>(&cfg[0x1141]), 11);
  if (cfg[0x114C] != 0)
    sceRegMgrSetStr(kRegKeyExt114C + slot_offset,
                    reinterpret_cast<const char*>(&cfg[0x114C]), 65);
}

void SetRegistryFromConfig(uint32_t account_number, const unsigned char* cfg) {
  WriteRegistryState(0, cfg);
  if (account_number > 1) {
    const int slot_offset = static_cast<int>((account_number - 1) * 65536);
    WriteRegistryState(slot_offset, cfg);
  }
}

void ApplyRegion(unsigned char* cfg, int sys_lang) {
  const char* country = "us";
  const char* lang = "en";
  const char* locale = "en-US";
  switch (sys_lang) {
    case 0: country = "jp"; lang = "ja"; locale = "ja-JP"; break;
    case 1: country = "us"; lang = "en"; locale = "en-US"; break;
    case 2: country = "fr"; lang = "fr"; locale = "fr-FR"; break;
    case 3: country = "es"; lang = "es"; locale = "es-ES"; break;
    case 4: country = "de"; lang = "de"; locale = "de-DE"; break;
    case 5: country = "it"; lang = "it"; locale = "it-IT"; break;
    case 6: country = "nl"; lang = "nl"; locale = "nl-NL"; break;
    case 7: country = "pt"; lang = "pt"; locale = "pt-PT"; break;
    case 8: country = "ru"; lang = "ru"; locale = "ru-RU"; break;
    case 9: country = "kr"; lang = "ko"; locale = "ko-KR"; break;
    case 10: country = "tw"; lang = "zh"; locale = "zh-TW"; break;
    case 11: country = "cn"; lang = "zh"; locale = "zh-CN"; break;
    case 12: country = "fi"; lang = "fi"; locale = "fi-FI"; break;
    case 13: country = "se"; lang = "sv"; locale = "sv-SE"; break;
    case 14: country = "dk"; lang = "da"; locale = "da-DK"; break;
    case 15: country = "no"; lang = "no"; locale = "no-NO"; break;
    case 16: country = "pl"; lang = "pl"; locale = "pl-PL"; break;
    case 17: country = "br"; lang = "pt"; locale = "pt-BR"; break;
    case 18: country = "gb"; lang = "en"; locale = "en-GB"; break;
    case 19: country = "tr"; lang = "tr"; locale = "tr-TR"; break;
    case 20: country = "mx"; lang = "es"; locale = "es-MX"; break;
    case 21: country = "sa"; lang = "ar"; locale = "ar-SA"; break;
    case 22: country = "ca"; lang = "fr"; locale = "fr-CA"; break;
    case 23: country = "cz"; lang = "cs"; locale = "cs-CZ"; break;
    case 24: country = "hu"; lang = "hu"; locale = "hu-HU"; break;
    case 25: country = "gr"; lang = "el"; locale = "el-GR"; break;
    case 26: country = "ro"; lang = "ro"; locale = "ro-RO"; break;
    case 27: country = "th"; lang = "th"; locale = "th-TH"; break;
    case 28: country = "vn"; lang = "vi"; locale = "vi-VN"; break;
    case 29: country = "id"; lang = "id"; locale = "id-ID"; break;
    default: break;
  }
  PatchStr(cfg, 0x1BE, country, 3);
  PatchStr(cfg, 0x1C1, lang, 6);
  PatchStr(cfg, 0x1C7, locale, 36);
}

void BuildConfig(unsigned char* cfg, const std::string& username,
                 uint64_t account_id) {
  const char* name = username.c_str();
  PatchStr(cfg, 0x04, name, 17);
  memcpy(&cfg[0x100], &account_id, sizeof(account_id));
  PatchStr(cfg, 0x1AD, name, 17);

  char country[3] = {};
  memcpy(country, &cfg[0x1BE], 2);
  if (country[0] == 0) {
    country[0] = 'u';
    country[1] = 's';
    country[2] = 0;
  }

  char np_email[65] = {};
  snprintf(np_email, sizeof(np_email), "%s@a8.%s.np.playstation.net", name,
           country);
  PatchStr(cfg, 0x108, np_email, 65);
  PatchStr(cfg, 0x1100, np_email, 65);
}

bool WriteFile(const char* path, const unsigned char* data, size_t len) {
  const int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
  if (fd < 0)
    return false;
  size_t offset = 0;
  bool ok = true;
  while (offset < len) {
    const ssize_t written = write(fd, data + offset, len - offset);
    if (written <= 0) {
      ok = false;
      break;
    }
    offset += static_cast<size_t>(written);
  }
  close(fd);
  return ok && offset == len;
}

}  // namespace

namespace np_signin {

bool IsPresent(int32_t user_id) {
  if (user_id <= 0)
    return false;
  const unsigned uid = static_cast<unsigned>(user_id);
  char auth_path[256] = {};
  char config_path[256] = {};
  snprintf(auth_path, sizeof(auth_path), "/system_data/priv/home/%x/np/auth.dat",
           uid);
  snprintf(config_path, sizeof(config_path), "/system_data/priv/home/%x/config.dat",
           uid);
  struct stat st = {};
  return access(auth_path, F_OK) == 0 && stat(config_path, &st) == 0 &&
         st.st_size == static_cast<off_t>(kNpConfigDatSize);
}

bool Apply(int32_t user_id, const std::string& username, uint64_t account_id,
           uint32_t account_number) {
  if (user_id <= 0 || account_id == 0 || account_number < 1 ||
      account_number > 16)
    return false;

  unsigned char cfg[kNpConfigDatSize];
  memcpy(cfg, kNpConfigDat, sizeof(cfg));

  int32_t sys_lang = -1;
  (void)sceSystemServiceParamGetInt(1, &sys_lang);
  ApplyRegion(cfg, sys_lang);
  BuildConfig(cfg, username, account_id);

  char dir[256] = {};
  char auth_path[256] = {};
  char config_path[256] = {};
  char stale_config_path[256] = {};
  const unsigned uid = static_cast<unsigned>(user_id);
  snprintf(dir, sizeof(dir), "/system_data/priv/home/%x/np", uid);
  snprintf(auth_path, sizeof(auth_path), "%s/auth.dat", dir);
  snprintf(config_path, sizeof(config_path), "/system_data/priv/home/%x/config.dat",
           uid);
  snprintf(stale_config_path, sizeof(stale_config_path), "%s/config.dat", dir);
  (void)mkdir(dir, 0755);
  (void)unlink(stale_config_path);

  if (!WriteFile(auth_path, kNpAuthDat, kNpAuthDatSize) ||
      !WriteFile(config_path, cfg, sizeof(cfg)))
    return false;

  SetRegistryFromConfig(account_number, cfg);
  return true;
}

}  // namespace np_signin
