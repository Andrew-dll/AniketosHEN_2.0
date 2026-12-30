/*
Copyright (C) 2026 ItsJokerZz

This program is free software; you can redistribute it and/or modify it
under the terms of the GNU General Public License as published by the
Free Software Foundation; either version 3, or (at your option) any
later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program; see the file COPYING. If not, see
<http://www.gnu.org/licenses/>.
*/

#include "aniketos_shell/folders/folders.hpp"

#include "folders_compat.hpp"

#include "aniketos_shell/core/boot_uri.hpp"
#include "aniketos_shell/rn_scripts/js_string.hpp"
#include "aniketos_shell/shell_menu/shell_menu.hpp"
#include "aniketos_shell/system_ui/system_dialogs.hpp"
#include "external_symbols.hpp"
#include "hooked_funcs.hpp"
#include "onion_cjson.hpp"
#include "ps5_settings_ui.hpp"
#include "settings_page_refresh.hpp"
#include "shellui_state.hpp"
#include "toolbox_i18n.hpp"
#include "toolbox_navigation.hpp"

#include <aniketos/distribution.h>
#include <aniketos/fs.h>
#include <aniketos/ipc_client.hpp>
#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <map>
#include <mutex>
#include <pthread.h>
#include <string>
#include <sys/stat.h>
#include <vector>

namespace {
constexpr char kFolderUriPrefix[] = "OnionHEN?Folder";
constexpr char kFoldersFilePath[] =
    ANIKETOS_DIST_USER_DATA_ROOT "/folders.json";
constexpr char kPickPageResource[] = "folder_pick.xml";
constexpr size_t kMaxFolderCount = 16;
constexpr size_t kMaxTitlesPerFolder = 64;
constexpr size_t kMaxFolderNameBytes = 32;
constexpr auto kOptionsMenuWindow = std::chrono::seconds(3);
constexpr auto kMenuRepeatWindow = std::chrono::seconds(1);
constexpr auto kRenameRequestWindow = std::chrono::seconds(60);
constexpr auto kSyncWaitWindow = std::chrono::seconds(5);
constexpr auto kPickRequestWindow = std::chrono::minutes(5);
constexpr int kPageCloseDelayFrames = 30;
constexpr int kNewFolderDelayFrames = 45;
constexpr int kKeyboardSettleFrames = 90;
constexpr int kKeyboardWaitFrames = 300;
constexpr int kImeEventsPerFrame = 32;
constexpr int kKeyboardMaxRetries = 2;
constexpr auto kKeyboardStolenWindow = std::chrono::seconds(5);
constexpr int kImeDialogWindow = 2;
constexpr uint32_t kImeCenter = 1;
constexpr uint32_t kImePressClose = 2;
constexpr uint32_t kImePressEnter = 3;
constexpr uint32_t kImeConfirmPreedit = 5;
constexpr uint32_t kImeInsertText = 6;
constexpr uint32_t kImeBackspace = 9;
constexpr uint32_t kImeDeleteAllBeforeCaret = 10;
constexpr uint32_t kImeDeleteAll = 11;
constexpr uint32_t kImeAbort = 23;
constexpr uint32_t kImeUpdateText = 38;
constexpr uint32_t kImeTerminate = 43;
constexpr char kImeNamespace[] = "Sce.PlayStation.Core.Ime";
constexpr char kHomeUri[] = "pshomeui:navigateToHome";

using Clock = std::chrono::steady_clock;
using Folder = FolderSummary;

struct ImePosition {
  float x;
  float y;
  uint32_t horizontal;
  uint32_t vertical;
};

std::mutex folder_store_mutex;
std::mutex title_space_mutex;
std::map<std::string, char> title_spaces;
std::string pending_options_title;
Clock::time_point pending_options_at;
std::string active_options_menu_title;
Clock::time_point active_options_menu_until;
int pending_rename_index = -1;
Clock::time_point pending_rename_time;
std::string new_folder_request_title;
std::string pick_request_title;
Clock::time_point pick_request_time;
bool return_to_home = false;
std::string pending_delete_folder;
int pages_to_close = 0;
int page_close_delay = 0;
FolderDraftView folder_draft_view;
unsigned folders_data_version = 1;
bool sync_wait_active = false;
std::map<unsigned, std::string> synced_instance_state;
Clock::time_point sync_wait_deadline;
bool keyboard_open_requested = false;
uint32_t keyboard_client_handle = 0;
uint32_t keyboard_queue_handle = 0;
int keyboard_open_delay = 0;
int keyboard_settings_wait = 0;
int keyboard_settle_frames = 0;
int keyboard_retry_count = 0;
Clock::time_point keyboard_opened_at;
std::string keyboard_current_text;
std::string keyboard_dialog_title =
    toolbox_i18n::tr("folders.rename_title");
bool keyboard_for_search = false;
bool keyboard_menu_hidden = false;
bool menu_folder_prompt_pending = false;
bool menu_folder_prompt_open = false;
bool menu_folder_prompt_rename = false;
int menu_folder_prompt_index = -1;
uint64_t menu_folder_prompt_token = 0;
std::mutex search_state_mutex;
std::string search_initial_text;
std::string search_result_text;
int search_result_state = -1;
std::mutex pending_root_mutex;
std::string pending_root_resource;
std::mutex sort_page_mutex;
uint32_t sort_page_handle = 0;
bool sort_debug_pending = false;

bool is_media_application(const std::string &title);

std::string title_space(const std::string &title) {
  if (is_media_application(title))
    return "media";
  std::lock_guard<std::mutex> guard(title_space_mutex);
  const auto found = title_spaces.find(title);
  if (found != title_spaces.end())
    return found->second == 'm' ? "media" : "game";
  return "game";
}

std::string folder_effective_space(const Folder &folder) {
  if (folder.space == "game" || folder.space == "media")
    return folder.space;
  if (folder.titles.empty())
    return "game";
  for (const std::string &title : folder.titles)
    if (title_space(title) != "media")
      return "game";
  return "media";
}

bool is_valid_title(const std::string &id) {
  if (id.size() != 9 || id == "NPXS40071" || id == "NPXS40139")
    return false;

  for (unsigned char c : id)
    if (!std::isalnum(c))
      return false;

  return true;
}

std::vector<Folder> load_folders() {
  std::vector<Folder> folders;
  const std::string text = read_text_file_full(kFoldersFilePath);

  if (text.empty())
    return folders;

  onion_cjson::Root root(text);
  const cJSON *list =
      root && cJSON_IsObject(root.get())
          ? onion_cjson::item(root.get(), "folders")
          : nullptr;

  if (!cJSON_IsArray(list))
    return folders;

  const cJSON *entry = nullptr;

  cJSON_ArrayForEach(entry, list) {
    if (!cJSON_IsObject(entry) || folders.size() >= kMaxFolderCount)
      continue;

    Folder folder;
    const cJSON *name = onion_cjson::item(entry, "name");

    if (cJSON_IsString(name) && name->valuestring)
      folder.name = name->valuestring;

    const cJSON *space = onion_cjson::item(entry, "space");
    if (cJSON_IsString(space) && space->valuestring &&
        (std::strcmp(space->valuestring, "game") == 0 ||
         std::strcmp(space->valuestring, "media") == 0))
      folder.space = space->valuestring;

    const cJSON *titles = onion_cjson::item(entry, "titles");

    if (cJSON_IsArray(titles)) {
      const cJSON *title = nullptr;

      cJSON_ArrayForEach(title, titles) {
        if (cJSON_IsString(title) && title->valuestring &&
            folder.titles.size() < kMaxTitlesPerFolder &&
            is_valid_title(title->valuestring))
          folder.titles.push_back(title->valuestring);
      }
    }

    if (!folder.name.empty()) {
      folder.space = folder_effective_space(folder);
      folders.push_back(folder);
    }
  }

  return folders;
}

std::string build_folders_json(const std::vector<Folder> &folders,
                               bool include_icons = false) {
  std::string out = "[";
  std::vector<std::string> kept_icons;
  bool first = true;

  for (const Folder &folder : folders) {
    const std::string icon =
        include_icons ? folder_icon(folder.titles) : std::string();

    if (!icon.empty())
      kept_icons.push_back(icon);

    if (!first)
      out += ",";
    first = false;
    out += "{\"name\":" + JsString(folder.name) + ",\"titles\":[";

    for (size_t i = 0; i < folder.titles.size(); i++)
      out += (i ? "," : "") + JsString(folder.titles[i]);

    out += "],\"space\":" + JsString(folder_effective_space(folder)) +
           ",\"icon\":" + JsString(icon) + "}";
  }

  out += "]";

  if (include_icons)
    folder_icons_prune(kept_icons);

  return out;
}

bool save_folders_file(const std::vector<Folder> &folders) {
  const std::string text =
      "{\"folders\":" + build_folders_json(folders) + "}\n";
  const std::string temp_path = std::string(kFoldersFilePath) + ".tmp";
  FILE *file = std::fopen(temp_path.c_str(), "wb");

  if (!file)
    return false;

  bool written = std::fwrite(text.data(), 1, text.size(), file) == text.size();

  if (std::fclose(file) != 0)
    written = false;

  if (!written || std::rename(temp_path.c_str(), kFoldersFilePath) != 0) {
    std::remove(temp_path.c_str());
    return false;
  }

  chmod(kFoldersFilePath, 0644);

  return true;
}

int find_title_folder(const std::vector<Folder> &folders,
                      const std::string &title) {
  for (size_t i = 0; i < folders.size(); i++)
    for (const std::string &member : folders[i].titles)
      if (member == title)
        return static_cast<int>(i);

  return -1;
}

bool folder_id_index(const std::string &id, int *index) {
  if (id.size() != 9 || id.compare(0, 4, "NEXF") != 0)
    return false;

  int value = 0;
  for (size_t i = 4; i < id.size(); ++i) {
    const unsigned char c = static_cast<unsigned char>(id[i]);
    if (!std::isdigit(c))
      return false;
    value = value * 10 + (c - '0');
  }

  if (value <= 0)
    return false;

  if (index)
    *index = value - 1;
  return true;
}

int find_folder_for_title(const std::vector<Folder> &folders,
                          const std::string &title) {
  int index = -1;
  if (folder_id_index(title, &index))
    return index >= 0 && static_cast<size_t>(index) < folders.size() ? index
                                                                      : -1;
  return find_title_folder(folders, title);
}

void erase_title_from_folders(std::vector<Folder> &folders,
                              const std::string &title) {
  for (Folder &folder : folders)
    std::erase(folder.titles, title);
}

std::string next_default_folder_name(const std::vector<Folder> &folders) {
  for (int n = 1;; n++) {
    const std::string candidate =
        toolbox_i18n::format("folders.default_name_fmt", n);

    if (std::none_of(folders.begin(), folders.end(),
                     [&](const Folder &folder) {
                       return folder.name == candidate;
                     }))
      return candidate;
  }
}

void notify_folders_changed() {
  folders_data_version++;

  if (!home_folders_active()) {
    shellui_request_home_reload();
    return;
  }

  sync_wait_active = true;
  sync_wait_deadline = Clock::now() + kSyncWaitWindow;
}

std::string uri_query_value(const std::string &uri, const std::string &key) {
  const std::string token = key + "=";

  for (size_t at = uri.find(token); at != std::string::npos;
       at = uri.find(token, at + 1)) {
    if (at > 0 && uri[at - 1] != '&' && uri[at - 1] != '?')
      continue;

    const size_t start = at + token.size();
    const size_t end = uri.find('&', start);

    return uri.substr(start, end == std::string::npos ? end : end - start);
  }

  return {};
}

std::vector<std::string> load_folder_names() {
  std::lock_guard<std::mutex> guard(folder_store_mutex);
  std::vector<std::string> names;

  for (const Folder &folder : load_folders())
    names.push_back(folder.name);

  return names;
}

std::string sanitize_folder_name(const std::string &text) {
  std::string name;

  for (unsigned char c : text)
    if (c >= 0x20 && c != 0x7f && c != '\'')
      name.push_back(static_cast<char>(c));

  const size_t first = name.find_first_not_of(' ');

  if (first == std::string::npos)
    return {};

  name = name.substr(first, name.find_last_not_of(' ') - first + 1);

  if (name.size() > kMaxFolderNameBytes) {
    name.resize(kMaxFolderNameBytes);

    while (!name.empty() &&
           (static_cast<unsigned char>(name.back()) & 0xC0) == 0x80)
      name.pop_back();

    if (!name.empty() && static_cast<unsigned char>(name.back()) >= 0xC0)
      name.pop_back();
  }

  while (!name.empty() && name.back() == ' ')
    name.pop_back();

  return name;
}

int active_rename_index() {
  std::lock_guard<std::mutex> guard(folder_store_mutex);

  if (pending_rename_index < 0)
    return -1;

  if (Clock::now() - pending_rename_time > kRenameRequestWindow) {
    pending_rename_index = -1;
    return -1;
  }

  return pending_rename_index;
}

void rename_folder(size_t index, const std::string &text) {
  const std::string name = sanitize_folder_name(text);
  std::lock_guard<std::mutex> guard(folder_store_mutex);

  if (name.empty()) {
    pending_rename_index = -1;
    return;
  }

  std::vector<Folder> folders = load_folders();

  pending_rename_index = -1;

  if (index >= folders.size() || folders[index].name == name)
    return;

  for (size_t i = 0; i < folders.size(); i++)
    if (i != index && folders[i].name == name)
      return;

  folders[index].name = name;

  if (!save_folders_file(folders))
    return;

  notify_folders_changed();
}

std::string pending_new_folder_title() {
  std::lock_guard<std::mutex> guard(folder_store_mutex);

  return new_folder_request_title;
}

void create_new_folder(const std::string &text) {
  std::lock_guard<std::mutex> guard(folder_store_mutex);
  const std::string title = new_folder_request_title;

  new_folder_request_title.clear();

  if (title.empty())
    return;

  std::vector<Folder> folders = load_folders();
  std::string name = sanitize_folder_name(text);

  erase_title_from_folders(folders, title);

  const bool name_taken =
      !name.empty() &&
      std::any_of(folders.begin(), folders.end(), [&](const Folder &folder) {
        return folder.name == name;
      });

  if (name_taken)
    name.clear();

  if (name.empty())
    name = next_default_folder_name(folders);

  if (folders.size() >= kMaxFolderCount)
    return;

  folders.push_back({name, {title}, title_space(title)});

  if (!save_folders_file(folders))
    return;

  notify_folders_changed();
}

MonoClass *find_ime_class(const char *name) {
  static MonoImage *image = nullptr;

  if (!image)
    image = get_dll_image("Sce.PlayStation.Ime.dll");

  return image ? mono_class_from_name(image, kImeNamespace, name) : nullptr;
}

MonoClassField *find_object_field(MonoObject *object, const char *name) {
  return object ? mono_class_get_field_from_name(mono_object_get_class(object),
                                                 name)
                : nullptr;
}

void set_object_field(MonoObject *object, const char *name, void *value) {
  if (MonoClassField *field = find_object_field(object, name))
    mono_field_set_value(object, field, value);
}

uint32_t read_uint_field(MonoObject *object, const char *name) {
  uint32_t value = 0;

  if (MonoClassField *field = find_object_field(object, name))
    mono_field_get_value(object, field, &value);

  return value;
}

MonoObject *create_ime_event_queue() {
  MonoClass *edit =
      pui_class("Sce.PlayStation.PUI.UI3", "TextFieldEditIme");
  MonoClassField *history =
      edit ? mono_class_get_field_from_name(edit, "imeEventHistory") : nullptr;
  MonoClass *queue_class =
      history ? mono_class_from_mono_type(mono_field_get_type(history))
              : nullptr;
  MonoRoot queue(new_object(queue_class));

  if (!queue.get())
    return nullptr;

  int ok = 0;

  invoke_managed(find_method(queue_class, ".ctor", 0), queue.get(), nullptr,
                 &ok);

  if (!ok) {
    int capacity = kImeEventsPerFrame;
    void *args[] = {&capacity};

    invoke_by_desc(queue_class, ":.ctor(int)", queue.get(), args, &ok);
  }

  return ok ? queue.get() : nullptr;
}

void close_ime_keyboard() {
  if (MonoObject *client = handle_target(keyboard_client_handle))
    invoke_managed(find_method(mono_object_get_class(client), "Close", 0),
                   client);

  release_handle(&keyboard_client_handle);
  release_handle(&keyboard_queue_handle);
  keyboard_current_text.clear();
}

bool open_ime_keyboard(const std::string &name) {
  MonoClass *client_class = find_ime_class("ImeClient");
  MonoClass *param_class = find_ime_class("ImeParam");
  MonoClass *handler_class = find_ime_class("ImeEventHandler");
  MonoImage *corlib = get_dll_image("mscorlib.dll");
  MonoClass *delegate_class =
      corlib ? mono_class_from_name(corlib, "System", "Delegate") : nullptr;

  if (!client_class || !param_class || !handler_class || !delegate_class)
    return false;

  MonoRoot client(new_instance(client_class));
  MonoRoot queue(create_ime_event_queue());
  MonoRoot blank(new_instance(param_class));

  if (!client.get() || !queue.get() || !blank.get())
    return false;

  MonoObject *initial = blank.get();
  void *init_args[] = {&initial};
  int ok = 0;

  invoke_managed(find_method(client_class, "InitImeParam", 1), client.get(),
                 init_args, &ok);

  MonoRoot param(ok && initial ? initial : blank.get());
  MonoString *enqueue_method = mono_string_new(Root_Domain, "Enqueue");
  void *bind_args[] = {class_type_object(handler_class), queue.get(),
                       enqueue_method};
  MonoRoot handler(invoke_by_desc(delegate_class,
                                  ":CreateDelegate(System.Type,object,string)",
                                  nullptr, bind_args, &ok));

  if (!handler.get())
    return false;

  MonoObject *settings = param.get();
  int user = -1;
  int window = kImeDialogWindow;
  uint32_t max_length = kMaxFolderNameBytes;
  ImePosition position = {960.0f, 540.0f, kImeCenter, kImeCenter};

  if (!sceUserServiceGetForegroundUser(&user))
    set_object_field(settings, "UserId", &user);

  set_object_field(settings, "ImeType", &window);
  set_object_field(settings, "MaxStringLength", &max_length);
  set_object_field(settings, "DialogPositionInfo", &position);
  set_object_field(
      settings, "Title",
      mono_string_new(Root_Domain, keyboard_dialog_title.c_str()));
  set_object_field(settings, "InitString",
                   mono_string_new(Root_Domain, name.c_str()));
  set_object_field(settings, "Handler", handler.get());

  void *open_args[] = {settings};
  MonoObject *result = invoke_managed(find_method(client_class, "Open", 1),
                                      client.get(), open_args, &ok);
  const int code = ok ? MonoResult<int>(result) : -1;

  if (!ok || code < 0) {
    invoke_managed(find_method(client_class, "Close", 0), client.get());
    return false;
  }

  keyboard_client_handle = mono_gchandle_new(client.get(), 0);
  keyboard_queue_handle = mono_gchandle_new(queue.get(), 0);
  keyboard_current_text = name;
  keyboard_opened_at = Clock::now();

  return true;
}

bool dequeue_keyboard_event(MonoObject *queue, uint32_t &event_id,
                            std::string &event_text,
                            bool &has_confirmed_text) {
  MonoClass *queue_class = mono_object_get_class(queue);
  int ok = 0;
  const int count = MonoResult<int>(invoke_managed(
      property_accessor(queue_class, "Count", false), queue, nullptr, &ok));

  if (!ok || count <= 0)
    return false;

  MonoRoot event(invoke_managed(find_method(queue_class, "Dequeue", 0), queue,
                                nullptr, &ok));

  if (!ok || !event.get())
    return false;

  event_id = read_uint_field(event.get(), "Id");

  MonoRoot param(get_field_value(event.get(), "Param"));
  MonoString *confirmed =
      param.get() ? reinterpret_cast<MonoString *>(
                        get_field_value(param.get(), "ConfirmedString"))
                  : nullptr;

  has_confirmed_text = confirmed != nullptr;
  event_text = Mono_to_String(confirmed);

  return true;
}

void erase_last_utf8_char(std::string &text) {
  while (!text.empty()) {
    const unsigned char last = static_cast<unsigned char>(text.back());

    text.pop_back();

    if ((last & 0xC0) != 0x80)
      break;
  }
}

void check_sync_timeout() {
  bool reload = false;

  {
    std::lock_guard<std::mutex> guard(folder_store_mutex);

    if (sync_wait_active && Clock::now() > sync_wait_deadline) {
      sync_wait_active = false;
      reload = true;
    }
  }

  if (reload)
    shellui_request_home_reload();
}

void process_page_close_queue() {
  if (pages_to_close <= 0)
    return;

  if (toolbox_is_stack_under_transition())
    return;

  if (page_close_delay > 0) {
    page_close_delay--;
    return;
  }

  pages_to_close--;
  page_close_delay = kPageCloseDelayFrames;

  if (!close_settings_page()) {
    pages_to_close = 0;
    return_to_home = true;
  }
}

void complete_search(const std::string &text, bool accepted) {
  std::lock_guard<std::mutex> guard(search_state_mutex);

  search_result_text = text;
  search_result_state = accepted ? 1 : 0;
}

void request_keyboard(const std::string &title, bool for_search,
                      int delay_frames) {
  keyboard_dialog_title = title;
  keyboard_for_search = for_search;
  keyboard_open_requested = true;
  keyboard_retry_count = 0;
  keyboard_open_delay = delay_frames;
  keyboard_settings_wait = 0;
  keyboard_settle_frames = 0;
}

void retry_keyboard_request() {
  keyboard_retry_count++;
  keyboard_open_requested = true;
  keyboard_open_delay = kNewFolderDelayFrames;

  std::lock_guard<std::mutex> guard(folder_store_mutex);
  pending_rename_time = Clock::now();
}

void hide_menu_for_folder_keyboard() {
  keyboard_menu_hidden =
      AniketosShell::ShellMenu::IsVisible();
  if (keyboard_menu_hidden)
    AniketosShell::ShellMenu::Hide();
}

void show_menu_after_folder_keyboard() {
  if (!keyboard_menu_hidden)
    return;
  keyboard_menu_hidden = false;
  AniketosShell::ShellMenu::Show();
}

void process_keyboard_request() {
  if (!keyboard_open_requested)
    return;

  if (keyboard_for_search) {
    std::string initial;

    {
      std::lock_guard<std::mutex> guard(search_state_mutex);
      initial = search_initial_text;
    }

    keyboard_open_requested = false;
    close_ime_keyboard();

    if (!open_ime_keyboard(initial)) {
      keyboard_for_search = false;
      complete_search(initial, false);
    }

    return;
  }

  if (keyboard_open_delay > 0) {
    keyboard_open_delay--;
    return;
  }

  if (settings_page_open() && keyboard_settings_wait < kKeyboardWaitFrames) {
    keyboard_settings_wait++;
    keyboard_settle_frames = 0;
    return;
  }

  if (keyboard_settle_frames < kKeyboardSettleFrames) {
    keyboard_settle_frames++;
    return;
  }

  keyboard_settings_wait = 0;
  keyboard_settle_frames = 0;
  keyboard_open_requested = false;
  close_ime_keyboard();

  const int index = active_rename_index();
  const std::string creating = pending_new_folder_title();
  std::string initial;

  if (!creating.empty()) {
    std::lock_guard<std::mutex> guard(folder_store_mutex);
    initial = next_default_folder_name(load_folders());
  } else if (index >= 0) {
    const std::vector<std::string> names = load_folder_names();

    if (static_cast<size_t>(index) >= names.size())
      return;

    initial = names[static_cast<size_t>(index)];
  } else {
    return;
  }

  if (open_ime_keyboard(initial))
    return;

  if (keyboard_retry_count >= kKeyboardMaxRetries) {
    if (!creating.empty())
      create_new_folder("");
    return;
  }

  retry_keyboard_request();
}

void process_keyboard_events() {
  if (!keyboard_client_handle)
    return;

  MonoObject *client = handle_target(keyboard_client_handle);
  MonoObject *queue = handle_target(keyboard_queue_handle);
  bool done = false;
  bool accepted = false;
  uint32_t closed_by_event = 0;
  std::string result_text;

  if (client)
    invoke_managed(find_method(mono_object_get_class(client), "Update", 0),
                   client);

  for (int i = 0; queue && !done && i < kImeEventsPerFrame; i++) {
    uint32_t event_id = 0;
    std::string event_text;
    bool has_confirmed_text = false;

    if (!dequeue_keyboard_event(queue, event_id, event_text,
                                has_confirmed_text))
      break;

    switch (event_id) {
    case kImeConfirmPreedit:
    case kImeInsertText:
      keyboard_current_text += event_text;
      break;

    case kImeUpdateText:
      if (has_confirmed_text)
        keyboard_current_text = event_text;
      break;

    case kImeBackspace:
      erase_last_utf8_char(keyboard_current_text);
      break;

    case kImeDeleteAllBeforeCaret:
    case kImeDeleteAll:
      keyboard_current_text.clear();
      break;

    case kImePressEnter:
      result_text = event_text.empty() ? keyboard_current_text : event_text;
      accepted = done = true;
      break;

    case kImePressClose:
    case kImeAbort:
    case kImeTerminate:
      closed_by_event = event_id;
      done = true;
      break;
    }
  }

  if (!done)
    return;

  if (keyboard_for_search) {
    close_ime_keyboard();
    keyboard_for_search = false;
    complete_search(result_text, accepted);
    return;
  }

  const int index = active_rename_index();
  const bool creating = !pending_new_folder_title().empty();

  close_ime_keyboard();

  if (!accepted) {
    const bool keyboard_stolen =
        closed_by_event != kImePressClose && (index >= 0 || creating) &&
        keyboard_retry_count < kKeyboardMaxRetries &&
        Clock::now() - keyboard_opened_at <= kKeyboardStolenWindow;

    if (keyboard_stolen) {
      retry_keyboard_request();
      return;
    }

    if (creating)
      create_new_folder("");

    return;
  }

  if (creating)
    create_new_folder(result_text);
  else if (index >= 0)
    rename_folder(index, result_text);
}

void process_home_navigation() {
  if (!return_to_home || !(boot_orig || boot_orig_2))
    return;

  return_to_home = false;

  MonoRoot home(
      reinterpret_cast<MonoObject *>(mono_string_new(Root_Domain, kHomeUri)));
  MonoRoot none(
      reinterpret_cast<MonoObject *>(mono_string_new(Root_Domain, "")));

  if (!home.get() || !none.get())
    return;

  if (boot_orig)
    boot_orig(reinterpret_cast<MonoString *>(home.get()), 0,
              reinterpret_cast<MonoString *>(none.get()));
  else
    boot_orig_2(reinterpret_cast<MonoString *>(home.get()), 0);
}

MonoClass *find_ui_manager_class(const char *name) {
  MonoImage *image = get_dll_image(legacy_dec.c_str());

  return image ? mono_class_from_name(image, UI3_dec.c_str(), name) : nullptr;
}

bool parse_sort_resource_slot(const std::string &resource, int *slot) {
  if (!resource.ends_with(".xml"))
    return false;

  size_t start = resource.rfind(kFolderSortFile);

  if (start == std::string::npos)
    return false;

  start += sizeof(kFolderSortFile) - 1;
  const size_t end = resource.size() - 4;

  if (start >= end)
    return false;

  int value = 0;

  for (size_t i = start; i < end; i++) {
    const unsigned char c = static_cast<unsigned char>(resource[i]);

    if (!std::isdigit(c))
      return false;

    const int digit = c - '0';

    if (value > (std::numeric_limits<int>::max() - digit) / 10)
      return false;

    value = value * 10 + digit;
  }

  if (slot)
    *slot = value;

  return true;
}
}

bool settings_page_open() {
  MonoClass *klass = find_ui_manager_class("UIManager");
  MonoObject *manager = get_property_object(klass, nullptr, "Instance");

  return manager &&
         get_property_object(klass, manager, "CurrentScene") != nullptr;
}

bool close_settings_page() {
  MonoClass *klass = find_ui_manager_class("UIManager");
  MonoObject *manager = get_property_object(klass, nullptr, "Instance");
  MonoMethod *pop = find_method(klass, "Pop", 1);
  int animation = 0;
  int ok = 0;
  void *args[] = {&animation};

  if (manager && pop)
    invoke_managed(pop, manager, args, &ok);

  return ok != 0 || toolbox_pop_page();
}

std::string folder_title_space(const std::string &title) {
  return title_space(title);
}

std::vector<FolderOption> folder_options(const std::string &title) {
  std::vector<FolderOption> options;

  if (!is_valid_title(title))
    return options;

  std::lock_guard<std::mutex> guard(folder_store_mutex);
  const std::vector<Folder> folders = load_folders();
  const int current = find_title_folder(folders, title);
  if (current < 0)
    return options;

  options.push_back({"MENU_ID_FOLDER_REMOVE",
                     toolbox_i18n::format("folders.remove_from_fmt",
                                          folders[current].name.c_str()),
                     std::string(kFolderUriPrefix) + "Remove&titleid=" + title});
  return options;
}

FolderUri handle_folder_uri(const std::string &uri) {
  const size_t prefix_at = uri.find(kFolderUriPrefix);

  if (prefix_at == std::string::npos)
    return FolderUri::NotOurs;

  const std::string action =
      uri.substr(prefix_at + sizeof(kFolderUriPrefix) - 1);
  const std::string title = uri_query_value(uri, "titleid");

  if (!is_valid_title(title))
    return FolderUri::Done;

  std::unique_lock<std::mutex> guard(folder_store_mutex);
  std::vector<Folder> folders = load_folders();
  std::string result;

  if (action.starts_with("Pick")) {
    pick_request_title = title;
    pick_request_time = Clock::now();
    folder_draft_view = FolderDraftView{};

    return FolderUri::OpenPick;
  }

  if (action.starts_with("Edit")) {
    const int index = find_folder_for_title(folders, title);

    if (index < 0)
      return FolderUri::Done;

    folder_draft_view = FolderDraftView{};
    folder_draft_view.active = true;
    folder_draft_view.edit = true;
    folder_draft_view.slot = index;
    folder_draft_view.folder = folders[index].name;
    folder_draft_view.titles = folders[index].titles;

    return FolderUri::OpenEdit;
  }

  if (action.starts_with("Rename")) {
    const int index = find_folder_for_title(folders, title);

    if (index < 0)
      return FolderUri::Done;

    pending_rename_index = index;
    pending_rename_time = Clock::now();
    new_folder_request_title.clear();
    request_keyboard(toolbox_i18n::tr("folders.rename_title"), false, 0);

    return FolderUri::OpenRename;
  }

  if (action.starts_with("Delete")) {
    const int index = find_folder_for_title(folders, title);

    if (index >= 0) {
      const std::string folder_name =
          folders[static_cast<size_t>(index)].name;
      SystemDialogs::AlertOptions dialog;
      dialog.style = SystemDialogs::AlertStyle::Popup;
      dialog.title = toolbox_i18n::tr("vsh.folders.delete");
      dialog.message =
          toolbox_i18n::format("vsh.folders.delete_message", folder_name.c_str());
      dialog.positive = toolbox_i18n::tr("home_tabs.delete_yes");
      dialog.negative = toolbox_i18n::tr("home_tabs.delete_no");
      guard.unlock();
      if (SystemDialogs::ShowAlert(dialog))
        pending_delete_folder = folder_name;
      return FolderUri::Done;
    }
  } else if (action.starts_with("New")) {
    erase_title_from_folders(folders, title);

    if (folders.size() < kMaxFolderCount) {
      folders.push_back(
          {next_default_folder_name(folders), {title}, title_space(title)});
      result = "added to new " + folders.back().name;
    }
  } else if (action.starts_with("Remove")) {
    const int index = find_title_folder(folders, title);

    if (index >= 0) {
      erase_title_from_folders(folders, title);
      result = "removed from its folder";
    }
  }

  if (result.empty())
    return FolderUri::Done;

  if (!save_folders_file(folders))
    return FolderUri::Done;

  notify_folders_changed();

  return FolderUri::Done;
}

namespace {

std::string running_game_title() {
  std::string title;
  int app_id = 0;

  if (!Get_Running_App_TID(title, app_id))
    return {};

  static constexpr const char *kShellTitles[] = {
      "NPXS40002", "NPXS40003", "NPXS40011", "NPXS40047", "NPXS40056",
      "NPXS40071", "NPXS40087", "NPXS40139"};
  for (const char *shell_title : kShellTitles)
    if (title == shell_title)
      return {};

  return title;
}

bool is_media_application(const std::string &title) {
  static constexpr const char *kMetaBases[] = {
      "/system_data/priv/appmeta/",
      "/user/appmeta/",
      "/system_data/priv/appmeta/external/",
      "/user/appmeta/external/",
  };

  for (const char *base : kMetaBases) {
    const std::string metadata =
        read_text_file_full(std::string(base) + title + "/param.json");

    if (metadata.empty())
      continue;

    onion_cjson::Root app(metadata);

    if (!app || !cJSON_IsObject(app.get()))
      return false;

    const cJSON *category =
        onion_cjson::item(app.get(), "applicationCategoryType");

    return cJSON_IsNumber(category) && category->valueint > 0;
  }

  return false;
}

std::string home_running_script(std::string *title_out = nullptr,
                                bool *media_out = nullptr) {
  const std::string running = running_game_title();
  static std::string cached_title;
  static bool cached_media = false;

  if (running != cached_title) {
    cached_title = running;
    cached_media = !running.empty() && is_media_application(running);
  }

  if (title_out)
    *title_out = running;
  if (media_out)
    *media_out = cached_media;

  const std::string global = kScriptGlobal;

  return global + ".__aniketosFoldersRunningTitle = " + JsString(running) +
         ";\n" + global + ".__aniketosFoldersRunningMedia = " +
         (cached_media ? "true" : "false") + ";\n" + global +
         ".__aniketosFoldersTitleIds = " +
         (g_settings.display_tids ? "true" : "false") + ";\n";
}

std::mutex versions_lock;
std::string versions_text = "{}";
std::atomic<unsigned> versions_generation{0};
std::atomic<bool> versions_busy{false};
std::atomic<bool> versions_loaded{false};
std::atomic<int64_t> versions_retry_after_ms{0};

int64_t steady_milliseconds() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(
             Clock::now().time_since_epoch())
      .count();
}

void *title_versions_thread(void *) {
  std::string blob;
  bool fetched = false;
  if (IPC_Client::getInstance(true).ListGameVersions(blob)) {
    onion_cjson::Root parsed(blob);
    if (parsed && cJSON_IsObject(parsed.get())) {
      const std::string text =
          onion_cjson::print_owned(cJSON_Duplicate(parsed.get(), 1));
      std::lock_guard<std::mutex> guard(versions_lock);
      if (!text.empty()) {
        fetched = true;
        if (text != versions_text) {
          versions_text = text;
          versions_generation++;
        }
      }
    }
  }
  if (fetched) {
    versions_loaded.store(true);
    versions_retry_after_ms.store(0);
  } else {
    versions_retry_after_ms.store(steady_milliseconds() + 5000);
  }
  versions_busy.store(false);
  return nullptr;
}

void refresh_title_versions() {
  if (!g_settings.display_tids || versions_busy.load())
    return;
  if (steady_milliseconds() < versions_retry_after_ms.load())
    return;
  if (versions_busy.exchange(true))
    return;

  pthread_t thread;
  if (pthread_create(&thread, nullptr, title_versions_thread, nullptr)) {
    versions_busy.store(false);
    versions_retry_after_ms.store(steady_milliseconds() + 5000);
  } else {
    pthread_detach(thread);
  }
}

std::string title_versions_script() {
  std::lock_guard<std::mutex> guard(versions_lock);
  return std::string(kScriptGlobal) + ".__aniketosFoldersVersions = " +
         versions_text + ";\n";
}

std::string folders_text_script() {
  return std::string(kScriptGlobal) + ".__aniketosFoldersText = {" +
         "\"folder\":" + JsString(toolbox_i18n::tr("folders.fallback_name")) +
         ",\"search\":" + JsString(toolbox_i18n::tr("folders.search_title")) +
         ",\"sort_default\":" +
         JsString(toolbox_i18n::tr("folders.sort_default")) +
         ",\"close_game\":" +
         JsString(toolbox_i18n::tr("folders.close_game")) +
         ",\"close_media\":" +
         JsString(toolbox_i18n::tr("folders.close_media")) +
         ",\"search_header\":" +
         JsString(toolbox_i18n::tr("folders.search_header_fmt")) + "};\n";
}
}

std::string hidden_tiles_script() {
  const struct {
    const char *title_id;
    bool shown;
  } tiles[] = {
      {"NPXS40037", g_settings.home_tile_ps_plus}, // PlayStation Plus
      {"NPXS40047", g_settings.home_tile_ps_store}, // PlayStation Store
      {"NPXS40053", g_settings.home_tile_discover}, // Discover
      {"NPXS40056", g_settings.home_tile_all_apps}, // All Apps
      {"NPXS40063", g_settings.home_tile_welcome}, // Welcome
      {"NPXS40305", g_settings.home_tile_live_tv}, // Live TV on PS5
  };

  std::string titles;
  for (const auto &tile : tiles) {
    if (tile.shown)
      continue;
    if (!titles.empty())
      titles += ", ";
    titles += std::string(tile.title_id) + ": true";
  }
  return std::string(kScriptGlobal) + ".__aniketosFoldersHiddenTiles = {" +
         titles + "};\n";
}

std::string home_folders_data(unsigned *version) {
  std::lock_guard<std::mutex> guard(folder_store_mutex);
  const std::vector<Folder> folders = load_folders();

  if (version)
    *version = folders_data_version;

  refresh_title_versions();

  const std::string global = kScriptGlobal;

  return global + ".__aniketosFoldersFolders = " +
         build_folders_json(folders, true) + ";\n" + global +
         ".__aniketosFoldersFoldersVersion = " +
         std::to_string(folders_data_version) + ";\n" +
         home_running_script() + title_versions_script() +
         hidden_tiles_script() + folders_text_script();
}

std::string folder_instance_state(const std::string &running, bool media) {
  return running + (media ? "|media" : "|game") +
         (g_settings.display_tids ? "|ids" : "") + "|" +
         std::to_string(versions_generation.load());
}

std::string home_folders_update(unsigned instance, unsigned seen,
                                unsigned *version, std::string *state_out) {
  std::lock_guard<std::mutex> guard(folder_store_mutex);
  *version = folders_data_version;

  std::string running;
  bool media = false;
  const std::string running_script = home_running_script(&running, &media);
  const std::string state = folder_instance_state(running, media);
  if (state_out)
    *state_out = state;
  const auto previous = synced_instance_state.find(instance);
  const bool running_changed =
      previous == synced_instance_state.end() || previous->second != state;

  if (running_changed || !versions_loaded.load())
    refresh_title_versions();

  if (!running_changed && seen == folders_data_version)
    return {};

  std::string script;

  if (running_changed)
    script = running_script + title_versions_script();

  if (seen != folders_data_version)
    script += std::string(kScriptGlobal) + ".__aniketosFoldersFoldersSync(" +
              build_folders_json(load_folders(), true) + ", " +
              std::to_string(folders_data_version) + ");\n";

  return script;
}

void home_folders_commit_state(unsigned instance, const std::string &state) {
  std::lock_guard<std::mutex> guard(folder_store_mutex);
  synced_instance_state[instance] = state;
}

void home_folders_synced(unsigned version) {
  std::lock_guard<std::mutex> guard(folder_store_mutex);

  if (version == folders_data_version)
    sync_wait_active = false;
}

void remember_folder_options(const std::string &title) {
  if (!is_valid_title(title))
    return;

  std::lock_guard<std::mutex> guard(folder_store_mutex);
  const std::vector<Folder> folders = load_folders();
  if (find_folder_for_title(folders, title) < 0)
    return;

  active_options_menu_title.clear();
  pending_options_title = title;
  pending_options_at = Clock::now();
}

FolderMenuStep folder_menu_step(const std::string &title,
                                std::string *folder_title) {
  std::lock_guard<std::mutex> guard(folder_store_mutex);
  const auto now = Clock::now();

  if (!active_options_menu_title.empty() && now < active_options_menu_until &&
      (title.empty() || title == active_options_menu_title))
    return FolderMenuStep::Drop;

  active_options_menu_title.clear();

  if (pending_options_title.empty())
    return FolderMenuStep::None;

  if (now - pending_options_at > kOptionsMenuWindow) {
    pending_options_title.clear();
    return FolderMenuStep::None;
  }

  if (!title.empty() && title != pending_options_title) {
    pending_options_title.clear();
    return FolderMenuStep::None;
  }

  const std::vector<Folder> folders = load_folders();
  if (find_folder_for_title(folders, pending_options_title) < 0) {
    pending_options_title.clear();
    return FolderMenuStep::None;
  }

  if (folder_title)
    *folder_title = pending_options_title;

  active_options_menu_title.swap(pending_options_title);
  active_options_menu_until = now + kMenuRepeatWindow;

  return FolderMenuStep::Start;
}

std::vector<FolderSummary> folder_list() {
  std::lock_guard<std::mutex> guard(folder_store_mutex);

  return load_folders();
}

bool folder_create_named(const std::string &text) {
  std::lock_guard<std::mutex> guard(folder_store_mutex);
  std::vector<Folder> folders = load_folders();
  if (folders.size() >= kMaxFolderCount)
    return false;
  std::string name = sanitize_folder_name(text);
  if (name.empty() || std::any_of(folders.begin(), folders.end(),
                                  [&](const Folder &folder) {
                                    return folder.name == name;
                                  }))
    name = next_default_folder_name(folders);
  folders.push_back({name, {}});
  if (!save_folders_file(folders))
    return false;
  notify_folders_changed();
  return true;
}

bool folder_rename_index(int index, const std::string &text) {
  std::lock_guard<std::mutex> guard(folder_store_mutex);
  std::vector<Folder> folders = load_folders();
  if (index < 0 || static_cast<size_t>(index) >= folders.size())
    return false;
  const std::string name = sanitize_folder_name(text);
  if (name.empty())
    return false;
  for (size_t i = 0; i < folders.size(); ++i)
    if (static_cast<int>(i) != index && folders[i].name == name)
      return false;
  if (folders[static_cast<size_t>(index)].name == name)
    return true;
  folders[static_cast<size_t>(index)].name = name;
  if (!save_folders_file(folders))
    return false;
  notify_folders_changed();
  return true;
}

bool folder_delete_index(int index) {
  std::lock_guard<std::mutex> guard(folder_store_mutex);
  std::vector<Folder> folders = load_folders();
  if (index < 0 || static_cast<size_t>(index) >= folders.size())
    return false;
  folders.erase(folders.begin() + index);
  if (!save_folders_file(folders))
    return false;
  notify_folders_changed();
  return true;
}

bool folder_move(int index, int delta) {
  std::lock_guard<std::mutex> guard(folder_store_mutex);
  std::vector<Folder> folders = load_folders();
  const int target = index + delta;
  if (index < 0 || static_cast<size_t>(index) >= folders.size() || target < 0 ||
      static_cast<size_t>(target) >= folders.size())
    return false;
  std::swap(folders[static_cast<size_t>(index)],
            folders[static_cast<size_t>(target)]);
  if (!save_folders_file(folders))
    return false;
  notify_folders_changed();
  return true;
}

bool folder_move_title(int index, int slot, int delta) {
  std::lock_guard<std::mutex> guard(folder_store_mutex);
  std::vector<Folder> folders = load_folders();
  if (index < 0 || static_cast<size_t>(index) >= folders.size())
    return false;
  std::vector<std::string> &titles = folders[static_cast<size_t>(index)].titles;
  const int target = slot + delta;
  if (slot < 0 || static_cast<size_t>(slot) >= titles.size() || target < 0 ||
      static_cast<size_t>(target) >= titles.size())
    return false;
  std::swap(titles[static_cast<size_t>(slot)],
            titles[static_cast<size_t>(target)]);
  if (!save_folders_file(folders))
    return false;
  notify_folders_changed();
  return true;
}

bool folder_remove_title_at(int index, int slot) {
  std::lock_guard<std::mutex> guard(folder_store_mutex);
  std::vector<Folder> folders = load_folders();
  if (index < 0 || static_cast<size_t>(index) >= folders.size())
    return false;
  std::vector<std::string> &titles = folders[static_cast<size_t>(index)].titles;
  if (slot < 0 || static_cast<size_t>(slot) >= titles.size())
    return false;
  titles.erase(titles.begin() + slot);
  if (!save_folders_file(folders))
    return false;
  notify_folders_changed();
  return true;
}

bool folder_add_title(int index, const std::string &title) {
  std::lock_guard<std::mutex> guard(folder_store_mutex);
  std::vector<Folder> folders = load_folders();
  if (index < 0 || static_cast<size_t>(index) >= folders.size() ||
      !is_valid_title(title))
    return false;
  Folder &folder = folders[static_cast<size_t>(index)];
  const std::string space = title_space(title);
  if (!folder.titles.empty() && folder_effective_space(folder) != space)
    return false;
  std::vector<std::string> &titles = folder.titles;
  if (std::find(titles.begin(), titles.end(), title) != titles.end())
    return true;
  if (titles.size() >= kMaxTitlesPerFolder)
    return false;
  for (size_t i = 0; i < folders.size(); ++i)
    if (static_cast<int>(i) != index)
      std::erase(folders[i].titles, title);
  if (titles.empty())
    folder.space = space;
  titles.push_back(title);
  if (!save_folders_file(folders))
    return false;
  notify_folders_changed();
  return true;
}

void request_folder_name_keyboard(bool rename, int index) {
  if (SystemDialogs::PromptOpen() || menu_folder_prompt_open ||
      menu_folder_prompt_pending)
    return;

  keyboard_for_search = false;
  keyboard_open_requested = false;
  close_ime_keyboard();
  {
    std::lock_guard<std::mutex> guard(folder_store_mutex);
    pending_rename_index = -1;
    new_folder_request_title.clear();
    pick_request_title.clear();
  }
  menu_folder_prompt_pending = true;
  menu_folder_prompt_open = false;
  menu_folder_prompt_rename = rename;
  menu_folder_prompt_index = index;
  menu_folder_prompt_token = 0;
  hide_menu_for_folder_keyboard();
}

void pick_new_folder() {
  std::lock_guard<std::mutex> guard(folder_store_mutex);
  std::string title;

  if (!pick_request_title.empty() &&
      Clock::now() - pick_request_time <= kPickRequestWindow)
    title = pick_request_title;

  pick_request_title.clear();

  if (title.empty())
    return;

  new_folder_request_title = title;
  pending_rename_index = -1;
  request_keyboard(toolbox_i18n::tr("folders.folder_name_title"), false,
                   kNewFolderDelayFrames);

  pages_to_close = 1;
  page_close_delay = 0;
}

void request_search_keyboard(const std::string &current) {
  {
    std::lock_guard<std::mutex> guard(search_state_mutex);

    search_initial_text = current;
    search_result_text.clear();
    search_result_state = -1;
  }

  request_keyboard(toolbox_i18n::tr("folders.search_title"), true, 0);
}

int take_search_result(std::string &text) {
  std::lock_guard<std::mutex> guard(search_state_mutex);
  const int state = search_result_state;

  if (state >= 0) {
    text = search_result_text;
    search_result_state = -1;
  }

  return state;
}

void close_folder_pages(int pages) {
  pages_to_close = pages;
  page_close_delay = 0;
}

void folder_draft_begin(int slot) {
  std::lock_guard<std::mutex> guard(folder_store_mutex);
  const std::vector<Folder> folders = load_folders();
  const std::string title = pick_request_title;

  if (title.empty() ||
      Clock::now() - pick_request_time > kPickRequestWindow || slot < 0 ||
      static_cast<size_t>(slot) >= folders.size()) {
    folder_draft_view = FolderDraftView{};
    return;
  }

  const Folder &folder = folders[slot];

  if (folder_draft_view.active && folder_draft_view.slot == slot &&
      folder_draft_view.folder == folder.name &&
      folder_draft_view.added == title &&
      folder_draft_view.titles.size() == folder.titles.size() + 1)
    return;

  folder_draft_view = FolderDraftView{};
  folder_draft_view.active = true;
  folder_draft_view.slot = slot;
  folder_draft_view.folder = folder.name;
  folder_draft_view.added = title;
  folder_draft_view.titles.push_back(title);

  for (const std::string &member : folder.titles)
    if (member != title)
      folder_draft_view.titles.push_back(member);
}

FolderDraftView folder_draft() {
  std::lock_guard<std::mutex> guard(folder_store_mutex);

  return folder_draft_view;
}

int folder_draft_swap(int slot, int delta) {
  std::lock_guard<std::mutex> guard(folder_store_mutex);
  const int count = static_cast<int>(folder_draft_view.titles.size());
  const int target = slot + delta;

  if (!folder_draft_view.active || slot < 0 || slot >= count || target < 0 ||
      target >= count)
    return -1;

  std::swap(folder_draft_view.titles[slot], folder_draft_view.titles[target]);
  return target;
}

bool folder_sort_filter_pad(GamePadData &data) {
  const uint32_t down = data.ButtonsDown;
  if (!(down & (L1 | R1)))
    return false;
  const bool left = (down & L1) && !(down & R1);
  const bool right = (down & R1) && !(down & L1);
  if (!left && !right)
    return false;

  MonoObject *page = nullptr;
  {
    std::lock_guard<std::mutex> guard(sort_page_mutex);
    if (sort_page_handle && mono_gchandle_get_target)
      page = mono_gchandle_get_target(sort_page_handle);
  }
  if (!page)
    return false;

  const std::string focused = aniketos::shellui::settings::focused(page);
  if (!focused.starts_with(kFolderSlotPrefix))
    return false;
  const std::string digits = focused.substr(sizeof(kFolderSlotPrefix) - 1);
  if (digits.empty() ||
      digits.find_first_not_of("0123456789") != std::string::npos)
    return false;
  const int slot = std::atoi(digits.c_str());
  const int target = folder_draft_swap(slot, left ? -1 : 1);
  if (target >= 0)
    aniketos::shellui::settings::refresh(
        page, std::string(kFolderSlotPrefix) + std::to_string(target));

  const uint32_t taken = L1 | R1;
  data.Buttons = GamePadButtons(data.Buttons & ~taken);
  data.ButtonsPrev = GamePadButtons(data.ButtonsPrev & ~taken);
  data.ButtonsDown = GamePadButtons(data.ButtonsDown & ~taken);
  data.ButtonsUp = GamePadButtons(data.ButtonsUp & ~taken);
  return true;
}

void folder_sort_bind_page(MonoObject *page) {
  {
    std::lock_guard<std::mutex> guard(sort_page_mutex);
    sort_debug_pending = false;
  }
  if (!page || !mono_gchandle_new || !mono_gchandle_get_target ||
      !mono_gchandle_free)
    return;
  std::lock_guard<std::mutex> guard(sort_page_mutex);
  if (sort_page_handle &&
      mono_gchandle_get_target(sort_page_handle) == page)
    return;
  if (sort_page_handle)
    mono_gchandle_free(sort_page_handle);
  sort_page_handle = mono_gchandle_new(page, 1);
}

bool folder_sort_debug_page_pending() {
  std::lock_guard<std::mutex> guard(sort_page_mutex);
  return sort_debug_pending;
}

void folder_sort_release_page(MonoObject *page) {
  std::lock_guard<std::mutex> guard(sort_page_mutex);
  sort_debug_pending = false;
  if (!sort_page_handle || !mono_gchandle_get_target)
    return;
  if (page && mono_gchandle_get_target(sort_page_handle) != page)
    return;
  if (mono_gchandle_free)
    mono_gchandle_free(sort_page_handle);
  sort_page_handle = 0;
  std::lock_guard<std::mutex> store_guard(folder_store_mutex);
  folder_draft_view = FolderDraftView{};
}

bool folder_draft_commit() {
  std::lock_guard<std::mutex> guard(folder_store_mutex);

  if (!folder_draft_view.active)
    return false;

  const std::string folder_name = folder_draft_view.folder;
  const std::vector<std::string> drafted_titles = folder_draft_view.titles;

  std::vector<Folder> folders = load_folders();
  int index = -1;

  for (size_t i = 0; i < folders.size(); i++)
    if (folders[i].name == folder_name) {
      index = static_cast<int>(i);
      break;
    }

  if (index < 0) {
    folder_draft_view = FolderDraftView{};
    pick_request_title.clear();
    return false;
  }

  std::vector<std::string> titles;

  for (const std::string &title : drafted_titles)
    if (is_valid_title(title) && titles.size() < kMaxTitlesPerFolder &&
        std::find(titles.begin(), titles.end(), title) == titles.end())
      titles.push_back(title);

  for (size_t i = 0; i < folders.size(); i++)
    if (static_cast<int>(i) != index)
      for (const std::string &title : titles)
        std::erase(folders[i].titles, title);

  folders[index].titles = titles;

  if (!save_folders_file(folders))
    return false;

  folder_draft_view = FolderDraftView{};
  pick_request_title.clear();
  notify_folders_changed();

  return true;
}

void finish_menu_folder_prompt() {
  menu_folder_prompt_pending = false;
  menu_folder_prompt_open = false;
  menu_folder_prompt_rename = false;
  menu_folder_prompt_index = -1;
  menu_folder_prompt_token = 0;
}

void process_menu_folder_prompt() {
  if (!menu_folder_prompt_pending) {
    if (!menu_folder_prompt_open)
      return;
    if (!SystemDialogs::PromptPending(menu_folder_prompt_token)) {
      finish_menu_folder_prompt();
      show_menu_after_folder_keyboard();
      return;
    }
    bool confirmed = false;
    std::string typed;
    if (!SystemDialogs::PollPrompt(menu_folder_prompt_token, &confirmed, &typed))
      return;
    const bool rename = menu_folder_prompt_rename;
    const int index = menu_folder_prompt_index;
    menu_folder_prompt_open = false;
    menu_folder_prompt_token = 0;
    if (confirmed) {
      std::lock_guard<std::mutex> guard(folder_store_mutex);
      std::vector<Folder> folders = load_folders();
      const std::string name = sanitize_folder_name(typed);
      bool saved = true;
      if (rename) {
        if (index >= 0 && static_cast<size_t>(index) < folders.size() &&
            !name.empty()) {
          bool taken = false;
          for (size_t i = 0; i < folders.size(); ++i)
            if (static_cast<int>(i) != index && folders[i].name == name)
              taken = true;
          if (!taken && folders[static_cast<size_t>(index)].name != name) {
            folders[static_cast<size_t>(index)].name = name;
            saved = save_folders_file(folders);
            if (saved)
              notify_folders_changed();
          }
        }
      } else if (folders.size() < kMaxFolderCount) {
        std::string created = name;
        bool taken = !created.empty();
        while (taken && !created.empty()) {
          taken = false;
          for (const Folder &folder : folders)
            if (folder.name == created)
              taken = true;
          if (taken)
            created.clear();
        }
        if (created.empty())
          created = next_default_folder_name(folders);
        folders.push_back({created, {}});
        saved = save_folders_file(folders);
        if (saved)
          notify_folders_changed();
      }
      if (!saved)
        notify("%s", toolbox_i18n::tr("home_menu.folder.failed"));
    }
    finish_menu_folder_prompt();
    show_menu_after_folder_keyboard();
    return;
  }
  if (AniketosShell::ShellMenu::IsClosing() || SystemDialogs::PromptOpen())
    return;
  menu_folder_prompt_pending = false;
  const bool rename = menu_folder_prompt_rename;
  const int index = menu_folder_prompt_index;
  std::string initial;
  bool valid = true;
  {
    std::lock_guard<std::mutex> guard(folder_store_mutex);
    const std::vector<Folder> folders = load_folders();
    if (rename) {
      if (index < 0 || static_cast<size_t>(index) >= folders.size())
        valid = false;
      else
        initial = folders[static_cast<size_t>(index)].name;
    } else {
      initial = next_default_folder_name(folders);
    }
  }
  if (!valid) {
    finish_menu_folder_prompt();
    show_menu_after_folder_keyboard();
    return;
  }
  SystemDialogs::PromptOptions options;
  options.title = toolbox_i18n::tr(rename ? "folders.rename_title"
                                          : "folders.folder_name_title");
  options.message = toolbox_i18n::tr("folders.name_message");
  options.text = initial;
  options.positive = toolbox_i18n::tr(rename ? "home_tabs.save" : "home_tabs.create");
  options.negative = toolbox_i18n::tr("home_tabs.cancel");
  std::string failure;
  if (!SystemDialogs::ShowPrompt(options, &failure, nullptr,
                                 &menu_folder_prompt_token)) {
    finish_menu_folder_prompt();
    show_menu_after_folder_keyboard();
    return;
  }
  menu_folder_prompt_open = true;
}

void process_native_folder_delete() {
  std::string name;
  {
    std::lock_guard<std::mutex> guard(folder_store_mutex);
    name = pending_delete_folder;
  }
  if (name.empty())
    return;

  int button = -1;
  if (!SystemDialogs::PollAlert(&button))
    return;

  {
    std::lock_guard<std::mutex> guard(folder_store_mutex);
    if (pending_delete_folder != name)
      return;
    pending_delete_folder.clear();
  }

  if (button != 0)
    return;

  int found = -1;
  {
    std::lock_guard<std::mutex> guard(folder_store_mutex);
    const std::vector<Folder> folders = load_folders();
    for (size_t i = 0; i < folders.size(); ++i)
      if (folders[i].name == name) {
        found = static_cast<int>(i);
        break;
      }
  }
  if (found >= 0)
    folder_delete_index(found);
}

void run_pending_folder_edit() {
  check_sync_timeout();
  process_page_close_queue();
  process_keyboard_request();
  process_keyboard_events();
  process_menu_folder_prompt();
  process_native_folder_delete();
  process_home_navigation();
}

void folder_note_spaces(const std::string &text) {
  const size_t gap = text.find(' ');

  if (gap == std::string::npos)
    return;

  const std::string space = text.substr(0, gap);
  const char mark = space == "media" ? 'm' : space == "game" ? 'g' : 0;

  if (!mark)
    return;

  std::lock_guard<std::mutex> guard(title_space_mutex);
  size_t at = gap + 1;

  while (at < text.size()) {
    size_t end = text.find(',', at);

    if (end == std::string::npos)
      end = text.size();

    const std::string title = text.substr(at, end - at);

    if (is_valid_title(title))
      title_spaces[title] = mark;

    at = end + 1;
  }
}

bool folder_matches_pick(const FolderSummary &folder) {
  std::string title;

  {
    std::lock_guard<std::mutex> guard(folder_store_mutex);

    if (!pick_request_title.empty() &&
        Clock::now() - pick_request_time <= kPickRequestWindow)
      title = pick_request_title;
  }

  std::lock_guard<std::mutex> guard(title_space_mutex);
  const auto mine = title_spaces.find(title);

  if (mine == title_spaces.end())
    return true;

  for (const std::string &member : folder.titles) {
    const auto theirs = title_spaces.find(member);

    if (theirs != title_spaces.end())
      return theirs->second == mine->second;
  }

  return true;
}

namespace {

void ensure_sort_draft(int slot) {
  const FolderDraftView view = folder_draft();

  if (!view.active || !view.edit || view.slot != slot)
    folder_draft_begin(slot);
}
}

namespace Folders {

bool Enabled() {
  return !if_exists(ANIKETOS_DIST_USER_DATA_ROOT "/no_home_js");
}

void OpenSettingsPage(const std::string &resource) {
  {
    std::lock_guard<std::mutex> guard(pending_root_mutex);
    pending_root_resource = resource;
  }

  if (!shellui_open_toolbox()) {
    std::lock_guard<std::mutex> guard(pending_root_mutex);
    pending_root_resource.clear();
  }
}

bool ServePendingRootXml(std::string &xml) {
  std::string resource;

  {
    std::lock_guard<std::mutex> guard(pending_root_mutex);
    resource.swap(pending_root_resource);
  }

  if (resource.empty())
    return false;

  if (resource == kPickPageResource) {
    xml = folder_pick_xml("id_debug_settings");
    return true;
  }

  int slot = -1;

  if (parse_sort_resource_slot(resource, &slot)) {
    ensure_sort_draft(slot);
    const std::string root_id = "id_debug_settings";
    {
      std::lock_guard<std::mutex> guard(sort_page_mutex);
      sort_debug_pending = true;
    }
    ps5ui::Node model;
    if (!folder_sort_model(model, root_id.c_str()))
      return false;
    xml = aniketos::shellui::settings::publish(
        model, [root_id](ps5ui::Node &next) {
          return folder_sort_model(next, root_id.c_str());
        });
    return true;
  }

  return false;
}

std::string FolderSortResourceXml(const std::string &resource) {
  int slot = -1;

  if (parse_sort_resource_slot(resource, &slot))
    ensure_sort_draft(slot);

  ps5ui::Node model;
  if (!folder_sort_model(model))
    return {};
  return aniketos::shellui::settings::publish(
      model, [](ps5ui::Node &next) { return folder_sort_model(next); });
}

}
