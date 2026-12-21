#include "aniketos_shell/home/hidden_apps.hpp"

#include "aniketos_shell/home/title_info.hpp"
#include "aniketos_shell/system_ui/system_dialogs.hpp"
#include "aniketos_ui/small_file.hpp"
#include "hooked_funcs.hpp"
#include "onion_cjson.hpp"
#include "toolbox_i18n.hpp"

#include <aniketos/distribution.h>
#include <aniketos/fs.h>
#include <aniketos/settings.hpp>

#include <algorithm>
#include <mutex>
#include <string>
#include <sys/stat.h>
#include <utility>
#include <vector>

extern aniketos::Settings g_settings;

namespace HiddenApps {
namespace {

namespace TitleInfo = AniketosShell::TitleInfo;

constexpr const char *kFile = ANIKETOS_DIST_USER_DATA_ROOT "/hidden_apps.json";

std::mutex s_mutex;
bool s_loaded = false;
std::vector<std::string> s_titles;
std::vector<Entry> s_entries;
std::mutex s_request_mutex;
std::string s_request_title;
bool s_alert_open = false;
uint64_t s_alert_serial = 0;
std::string s_alert_title;

bool contains(const std::vector<std::string> &titles,
              const std::string &title_id) {
  return std::find(titles.begin(), titles.end(), title_id) != titles.end();
}

std::string read_param_name(const std::string &path) {
  std::string json;
  if (!AniketosUI::ReadSmallFile(path, 64 * 1024, json))
    return {};
  const std::string object_key = "\"localizedParameters\"";
  size_t cursor = json.find(object_key);
  if (cursor != std::string::npos) {
    cursor = json.find('{', cursor + object_key.size());
    if (cursor != std::string::npos) {
      const size_t close = json.find('}', cursor + 1);
      const size_t name_key = json.find("\"titleName\"", cursor + 1);
      if (name_key != std::string::npos &&
          (close == std::string::npos || name_key < close)) {
        const size_t colon = json.find(':', name_key + 11);
        if (colon != std::string::npos) {
          size_t first = json.find_first_not_of(" \t\r\n", colon + 1);
          if (first != std::string::npos && json[first] == '"') {
            std::string name;
            for (size_t i = first + 1; i < json.size(); ++i) {
              const char c = json[i];
              if (c == '"')
                return name;
              if (c == '\\' && i + 1 < json.size()) {
                const char escaped = json[++i];
                if (escaped == '"' || escaped == '\\' || escaped == '/')
                  name += escaped;
                else if (escaped == 'n')
                  name += '\n';
                else if (escaped == 'r')
                  name += '\r';
                else if (escaped == 't')
                  name += '\t';
                else
                  name += escaped;
              } else {
                name += c;
              }
            }
          }
        }
      }
    }
  }
  return {};
}

std::string display_name(const std::string &title_id) {
  const std::string name = TitleInfo::ReadName(title_id);
  if (!name.empty())
    return name;
  static constexpr const char *kMetaRoots[] = {
      "/user/appmeta/", "/user/appmeta/external/",
      "/system_data/priv/appmeta/", "/system_data/priv/appmeta/external/"};
  for (const char *root : kMetaRoots) {
    const std::string meta =
        read_param_name(std::string(root) + title_id + "/param.json");
    if (!meta.empty())
      return meta;
  }
  return title_id;
}

std::string cached_name_locked(const std::string &title_id) {
  for (const Entry &entry : s_entries)
    if (entry.title_id == title_id)
      return entry.name;
  return title_id;
}

std::vector<std::string> read_titles() {
  std::vector<std::string> titles;
  std::string text;
  if (!AniketosUI::ReadSmallFile(kFile, 64 * 1024, text))
    return titles;
  onion_cjson::Root root(text);
  if (!root)
    return titles;
  const cJSON *hidden = onion_cjson::item(root.get(), "hidden");
  if (!hidden)
    return titles;
  const cJSON *entry = nullptr;
  cJSON_ArrayForEach(entry, hidden) {
    if (cJSON_IsString(entry) && entry->valuestring &&
        TitleInfo::Usable(entry->valuestring) &&
        !contains(titles, entry->valuestring))
      titles.push_back(entry->valuestring);
  }
  return titles;
}

void ensure_loaded() {
  {
    std::lock_guard<std::mutex> lock(s_mutex);
    if (s_loaded)
      return;
  }
  std::vector<std::string> titles = read_titles();
  std::vector<Entry> entries;
  entries.reserve(titles.size());
  for (const std::string &title_id : titles)
    entries.push_back({title_id, display_name(title_id)});
  {
    std::lock_guard<std::mutex> lock(s_mutex);
    if (s_loaded)
      return;
    s_titles = std::move(titles);
    s_entries = std::move(entries);
    s_loaded = true;
  }
}

bool write_titles(const std::vector<std::string> &titles) {
  cJSON *root = cJSON_CreateObject();
  if (!root)
    return false;
  if (!cJSON_AddNumberToObject(root, "version", 1)) {
    cJSON_Delete(root);
    return false;
  }
  cJSON *hidden = cJSON_AddArrayToObject(root, "hidden");
  if (!hidden) {
    cJSON_Delete(root);
    return false;
  }
  for (const std::string &title_id : titles) {
    cJSON *item = cJSON_CreateString(title_id.c_str());
    if (!item || !cJSON_AddItemToArray(hidden, item)) {
      cJSON_Delete(item);
      cJSON_Delete(root);
      return false;
    }
  }
  const std::string text = onion_cjson::print_owned(root, true);
  if (text.empty())
    return false;
  if (!write_file_atomic(kFile, text.data(), text.size()))
    return false;
  chmod(kFile, 0644);
  return true;
}

enum class Change { None, Made };

template <typename Edit, typename Commit>
Change mutate_titles(Edit edit, Commit commit) {
  std::lock_guard<std::mutex> lock(s_mutex);
  std::vector<std::string> after = s_titles;
  if (!edit(after) || !write_titles(after))
    return Change::None;
  s_titles = std::move(after);
  commit();
  return Change::Made;
}

}

bool Allowed(const std::string &title_id) { return TitleInfo::Usable(title_id); }

bool FilterEnabled() { return g_settings.home_hide_apps; }

std::string SqlList() {
  if (!FilterEnabled())
    return {};
  ensure_loaded();
  std::lock_guard<std::mutex> lock(s_mutex);
  return TitleInfo::SqlList(s_titles);
}

void Hide(const std::string &title_id) {
  if (!TitleInfo::Usable(title_id))
    return;
  ensure_loaded();
  const std::string name = display_name(title_id);
  const Change change = mutate_titles(
      [&](std::vector<std::string> &titles) {
        if (contains(titles, title_id))
          return false;
        titles.push_back(title_id);
        return true;
      },
      [&] { s_entries.push_back({title_id, name}); });
  if (change != Change::Made)
    return;
  shellui_request_home_reload();
}

void RequestHide(const std::string &title_id) {
  if (!TitleInfo::Usable(title_id))
    return;
  std::lock_guard<std::mutex> lock(s_request_mutex);
  s_request_title = title_id;
}

void Tick() {
  std::string requested;
  bool open = false;
  uint64_t serial = 0;
  std::string alert_title;
  {
    std::lock_guard<std::mutex> lock(s_request_mutex);
    if (!s_alert_open) {
      if (s_request_title.empty())
        return;
      requested = std::move(s_request_title);
      s_request_title.clear();
    } else {
      open = true;
      serial = s_alert_serial;
      alert_title = s_alert_title;
    }
  }
  if (!open) {
    if (!TitleInfo::Usable(requested))
      return;
    SystemDialogs::AlertOptions dialog;
    dialog.style = SystemDialogs::AlertStyle::Popup;
    dialog.title = toolbox_i18n::tr("hideapp.confirm_title");
    dialog.message = TitleInfo::WithName("hideapp.confirm_message",
                                         display_name(requested));
    dialog.positive = toolbox_i18n::tr("hideapp.confirm_yes");
    dialog.negative = toolbox_i18n::tr("hideapp.confirm_no");
    std::string failure;
    if (!SystemDialogs::ShowAlert(dialog, &failure))
      return;
    std::lock_guard<std::mutex> lock(s_request_mutex);
    s_alert_open = true;
    s_alert_serial = SystemDialogs::AlertSerial();
    s_alert_title = requested;
    return;
  }
  if (SystemDialogs::AlertSerial() != serial) {
    std::lock_guard<std::mutex> lock(s_request_mutex);
    s_alert_open = false;
    s_alert_title.clear();
    return;
  }
  int result = -1;
  if (!SystemDialogs::PollAlert(&result))
    return;
  {
    std::lock_guard<std::mutex> lock(s_request_mutex);
    s_alert_open = false;
    s_alert_title.clear();
  }
  if (result == 0)
    Hide(alert_title);
}

void Show(const std::string &title_id) {
  if (!TitleInfo::Usable(title_id))
    return;
  ensure_loaded();
  std::string name;
  const Change change = mutate_titles(
      [&](std::vector<std::string> &titles) {
        const auto at = std::find(titles.begin(), titles.end(), title_id);
        if (at == titles.end())
          return false;
        titles.erase(at);
        name = cached_name_locked(title_id);
        return true;
      },
      [&] {
        s_entries.erase(
            std::remove_if(s_entries.begin(), s_entries.end(),
                           [&title_id](const Entry &entry) {
                             return entry.title_id == title_id;
                           }),
            s_entries.end());
      });
  if (change != Change::Made)
    return;
  shellui_request_home_reload();
  notify("%s", TitleInfo::WithName("hideapp.shown", name).c_str());
}

void ShowAll() {
  ensure_loaded();
  std::string names;
  const Change change = mutate_titles(
      [&](std::vector<std::string> &titles) {
        if (titles.empty())
          return false;
        titles.clear();
        names.clear();
        for (const Entry &entry : s_entries) {
          if (!names.empty())
            names += ", ";
          names += entry.name;
        }
        return true;
      },
      [] { s_entries.clear(); });
  if (change != Change::Made)
    return;
  shellui_request_home_reload();
  notify("%s", TitleInfo::WithName("hideapp.shown", names).c_str());
}

std::vector<Entry> List() {
  ensure_loaded();
  std::lock_guard<std::mutex> lock(s_mutex);
  return s_entries;
}

}
