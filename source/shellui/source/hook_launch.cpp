/* Copyright (C) 2025 OnionHEN / LightningMods */

#include "hooked_funcs.hpp"
#include "external_symbols.hpp"
#include "toolbox_i18n.hpp"
#include "aniketos_shell/games/game_options_menu.hpp"
#include "aniketos_shell/folders/folders.hpp"
#include <aniketos/platform.h>
#include <aniketos/system_tmp.h>
#include <cctype>
#include <cstring>
#include <fstream>
#include <string>
#include <strings.h>
#include <sys/stat.h>

#include "shellui_state.hpp"

void save_appid(int value, const char* filename) {
  mkdir(ANIKETOS_SYSTEM_TMP_ROOT, 0777);
  std::ofstream file(filename);
  file << value;
}

int LaunchApp(MonoString* titleId, uint64_t* args, int argsSize, LaunchAppParam* param) {
  if (!shellui_hooks_are_ready())
    return LaunchApp_orig ? LaunchApp_orig(titleId, args, argsSize, param) : -1;

  if (!if_exists(ANIKETOS_SYSTEM_TMP_PATCH_PLUGIN))
    return LaunchApp_orig(titleId, args, argsSize, param);

  notify("notify.app.launching", Mono_to_String(titleId).c_str());

  const int ret = LaunchApp_orig(titleId, args, argsSize, param);
  if (ret < 0)
    return ret;

  save_appid(ret, ANIKETOS_SYSTEM_TMP_APP_LAUNCHED);
  return ret;
}

static int read_regmgr_int(long regid, int* out_val) {
  int value = 0;
  if (!__sys_regmgr_call ||
      __sys_regmgr_call(2, regid, &value, out_val, SCE_REGMGR_INT_SIZE))
    return SCE_REGMGR_ERROR_PRM_REGID;
  return value;
}

int sceRegMgrGetInt_hook(long regid, int* out_val) {
  if (!shellui_hooks_are_ready())
    return read_regmgr_int(regid, out_val);

  if (g_settings.display_tids &&
      regid == SCE_REGMGR_ENT_KEY_DEVENV_TOOL_SHELLUI_disp_titleid) {
    if (out_val)
      *out_val = 1;
    return 0;
  }

  return read_regmgr_int(regid, out_val);
}

static std::string folder_option_title(const std::string& url) {
  const size_t query = url.find('?');
  if (query == std::string::npos)
    return {};

  size_t cursor = query;
  while (cursor < url.size()) {
    const size_t start = cursor + 1;
    size_t next = url.find('&', start);
    if (next == std::string::npos)
      next = url.size();
    for (const char* key : {"titleid=", "id="}) {
      const size_t key_len = strlen(key);
      if (next - start == key_len + 9 &&
          strncasecmp(url.data() + start, key, key_len) == 0) {
        const std::string title = url.substr(start + key_len, 9);
        bool valid = true;
        for (const char c : title)
          valid = valid && isalnum(static_cast<unsigned char>(c));
        if (valid)
          return title;
      }
    }
    cursor = next;
  }
  return {};
}

static MonoString* folder_mono_str(const char* text) {
  MonoDomain* domain = mono_domain_get ? mono_domain_get() : nullptr;
  if (!domain)
    domain = Root_Domain;
  if (!domain || !mono_string_new)
    return nullptr;
  return mono_string_new(domain, text);
}

static void add_folder_option(MonoObject* inst, MonoObject* array,
                              const char* id, const char* label,
                              const std::string& url) {
  if (!createJson)
    return;
  MonoString* id_text = folder_mono_str(id);
  MonoString* label_text = folder_mono_str(label);
  MonoString* url_text = folder_mono_str(url.c_str());
  MonoString* empty_action = folder_mono_str("");
  if (!id_text || !label_text || !url_text || !empty_action)
    return;
  createJson(inst, array, id_text, label_text, url_text, empty_action, nullptr,
             nullptr, true);
}

void createJson_hook(MonoObject* inst, MonoObject* array, MonoString* id,
                     MonoString* label, MonoString* actionUrl,
                     MonoString* actionId, MonoString* messageId,
                     MonoObject* subMenu, bool enable) {
  if (!shellui_hooks_are_ready()) {
    if (createJson)
      createJson(inst, array, id, label, actionUrl, actionId, messageId, subMenu,
                 enable);
    return;
  }

  const std::string id_str = Mono_to_String(id);
  const std::string url = actionUrl ? Mono_to_String(actionUrl) : std::string();

  if (Folders::Enabled()) {
    std::string folder_title;
    const FolderMenuStep step =
        folder_menu_step(folder_option_title(url), &folder_title);
    if (step == FolderMenuStep::Start) {
      const std::string suffix = "&titleid=" + folder_title;
      add_folder_option(inst, array, "MENU_ID_FOLDER_DELETE",
                        toolbox_i18n::tr("folders.menu_delete"),
                        std::string("OnionHEN?FolderDelete") + suffix);
      return;
    }
    if (step == FolderMenuStep::Drop)
      return;
  }

  if (!g_settings.aniketoshen_game_opts) {
    GameOptionsMenu::OnEntryOptionsOff(
        {inst, array, id_str, actionUrl, actionId, subMenu, enable});
    createJson(inst, array, id, label, actionUrl, actionId, messageId, subMenu,
               enable);
    return;
  }

  GameOptionsMenu::OnEntry(
      {inst, array, id_str, actionUrl, actionId, subMenu, enable});

  if (id_str == "MENU_ID_CHECK_PATCH")
    return;

  createJson(inst, array, id, label, actionUrl, actionId, messageId, subMenu,
             enable);
}
