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

#include "aniketos_shell/rn_scripts/js_string.hpp"
#include "aniketos_shell/rn_scripts/script_injector.hpp"
#include <aniketos/lnc.h>
#include <aniketos/system_tmp.h>
#include <aniketos/version.h>
#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <optional>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

namespace {
const char kCaptureScript[] =
#include "capture_js.inc"
    ;
const char kCoreScript[] =
#include "core_js.inc"
    ;
const char kHomeScript[] =
#include "home_js.inc"
    ;
const char kLibraryScript[] =
#include "library_js.inc"
    ;

constexpr char kLogTag[] = "[AFOLDERS]";
constexpr char kFoldersReady[] = "[AFOLDERS] folders tile list patched";
constexpr char kFoldersClose[] = "[AFOLDERS] folders close game";
constexpr char kFolderOptions[] = "[AFOLDERS] folders options ";
constexpr char kFoldersSync[] = "[AFOLDERS] folders sync ";
constexpr char kFoldersSort[] = "[AFOLDERS] folders sort ";
constexpr char kFoldersSpaces[] = "[AFOLDERS] folders spaces ";
constexpr char kSearchPoll[] = "[AFOLDERS] folders search poll ";
constexpr char kSearchOpen[] = "[AFOLDERS] folders search ";
constexpr size_t kMaxTrackedLibraries = 4;

std::atomic<bool> folders_active{false};
std::mutex folder_sort_lock;
std::string folder_sort_key;

std::string folder_sort_assignment() {
  std::lock_guard<std::mutex> guard(folder_sort_lock);

  return std::string(kScriptGlobal) + ".__aniketosFoldersFolderSort = \"" +
         folder_sort_key + "\";\n";
}

void remember_sort(const std::string &key) {
  if (key.size() > 64)
    return;

  for (const char c : key)
    if (!std::isalnum(static_cast<unsigned char>(c)) && c != '_' && c != '|')
      return;

  std::lock_guard<std::mutex> guard(folder_sort_lock);

  folder_sort_key = key;
}

struct TrackedApp {
  unsigned instance;
  uint32_t executor;
  bool home;
};

std::mutex apps_lock;
std::vector<TrackedApp> tracked_apps;
unsigned last_instance = 0;

constexpr char kHandleFile[] = ANIKETOS_SYSTEM_TMP_ROOT "/shellui_gchandles.txt";
std::atomic<bool> apps_adopted{false};

void save_handles() {
  mkdir(ANIKETOS_SYSTEM_TMP_ROOT, 0777);
  FILE *file = std::fopen(kHandleFile, "w");
  if (!file)
    return;

  std::fprintf(file, "%d %s\n", static_cast<int>(getpid()), ANIKETOSHEN_VERSION);
  for (const TrackedApp &app : tracked_apps)
    std::fprintf(file, "%u %u %d\n", app.instance, app.executor,
                 app.home ? 1 : 0);
  std::fclose(file);
}

void adopt_or_release_apps() {
  FILE *file = std::fopen(kHandleFile, "r");
  if (!file)
    return;

  int pid = 0;
  char revision[64] = {};
  std::vector<TrackedApp> found;

  if (std::fscanf(file, "%d %63s", &pid, revision) == 2 &&
      pid == static_cast<int>(getpid())) {
    unsigned instance = 0;
    unsigned handle = 0;
    int home = 0;
    while (std::fscanf(file, "%u %u %d", &instance, &handle, &home) == 3)
      found.push_back({instance, handle, home != 0});
  }
  std::fclose(file);

  bool has_home = false;
  for (const TrackedApp &app : found)
    has_home = has_home || app.home;

  if (has_home && std::strcmp(revision, ANIKETOSHEN_VERSION) == 0) {
    std::lock_guard<std::mutex> guard(apps_lock);
    tracked_apps = std::move(found);
    for (const TrackedApp &app : tracked_apps)
      last_instance = std::max(last_instance, app.instance);
    apps_adopted.store(true);
    return;
  }

  for (const TrackedApp &app : found)
    if (app.executor)
      mono_gchandle_free(app.executor);
  std::remove(kHandleFile);
}

std::string register_script_app(MonoObject *executor, bool home,
                                unsigned *instance) {
  std::lock_guard<std::mutex> guard(apps_lock);
  size_t libraries = 0;

  for (const TrackedApp &app : tracked_apps)
    if (!app.home)
      ++libraries;

  for (auto it = tracked_apps.begin(); it != tracked_apps.end();) {
    const bool library = !it->home;
    const bool drop =
        home ? it->home : (library && libraries >= kMaxTrackedLibraries);

    if (!drop) {
      ++it;
      continue;
    }

    if (library)
      --libraries;
    mono_gchandle_free(it->executor);
    it = tracked_apps.erase(it);
  }

  const unsigned created = ++last_instance;

  tracked_apps.push_back({created, mono_gchandle_new(executor, 0), home});
  save_handles();

  if (instance)
    *instance = created;

  return std::string(kScriptGlobal) +
         ".__aniketosFoldersInstance = " + std::to_string(created) + ";\n";
}

void unregister_script_app(unsigned instance) {
  std::lock_guard<std::mutex> guard(apps_lock);

  for (auto it = tracked_apps.begin(); it != tracked_apps.end(); ++it) {
    if (it->instance != instance)
      continue;

    mono_gchandle_free(it->executor);
    tracked_apps.erase(it);
    save_handles();
    return;
  }
}

void sync_folders(const std::string &args) {
  unsigned instance = 0;
  unsigned seen = 0;

  if (std::sscanf(args.c_str(), "%u %u", &instance, &seen) != 2)
    return;

  MonoObject *executor = nullptr;
  bool home = false;
  std::optional<MonoRoot> executor_root;

  {
    std::lock_guard<std::mutex> guard(apps_lock);

    for (const TrackedApp &app : tracked_apps) {
      if (app.instance != instance)
        continue;

      executor = handle_target(app.executor);
      executor_root.emplace(executor);
      home = app.home;
      break;
    }
  }

  if (!executor)
    return;

  unsigned version = 0;
  std::string state;
  const std::string script =
      home_folders_update(instance, seen, &version, &state);

  if (script.empty())
    return;

  if (ScriptInjector::Eval(executor, script.c_str(),
                           "aniketos-folders-sync.js")) {
    home_folders_commit_state(instance, state);
    if (home)
      home_folders_synced(version);
  }
}

void answer_search(const std::string &args) {
  const unsigned instance =
      static_cast<unsigned>(std::strtoul(args.c_str(), nullptr, 10));
  std::optional<MonoRoot> executor_root;

  {
    std::lock_guard<std::mutex> guard(apps_lock);

    for (const TrackedApp &app : tracked_apps) {
      if (app.instance != instance || app.home)
        continue;

      executor_root.emplace(handle_target(app.executor));
      break;
    }
  }

  MonoObject *executor = executor_root ? executor_root->get() : nullptr;
  if (!executor)
    return;

  std::string text;
  const int state = take_search_result(text);
  if (state < 0)
    return;

  const std::string script =
      std::string(kScriptGlobal) + ".__aniketosFoldersSearchDone(" +
      JsString(text) + ", " + (state ? "true" : "false") + ");\n";

  ScriptInjector::Eval(executor, script.c_str(),
                       "aniketos-folders-search.js");
}

void open_search(const std::string &args) {
  const size_t separator = args.find(' ');
  const std::string current =
      separator == std::string::npos ? std::string()
                                     : args.substr(separator + 1);

  request_search_keyboard(current);
}

bool is_library_bundle(const std::string &app) {
  return app.find("rnps-library") != std::string::npos;
}

template <size_t N>
std::string payload_after(const std::string &text, const char (&)[N]) {
  return text.substr(N - 1);
}
}

bool home_folders_active() {
  return folders_active.load() || apps_adopted.load();
}

namespace Folders {

void AdoptOrReleaseApps() {
  if (Enabled())
    adopt_or_release_apps();
}

void ArmApp(MonoObject *executor, const std::string &app, bool home) {
  if (!executor || !(home || is_library_bundle(app)))
    return;

  (void)ScriptInjector::Eval(executor, kCaptureScript,
                             "aniketos-folders-capture.js");
}

bool InjectApp(MonoObject *executor, const std::string &app, bool home) {
  if (!executor || !(home || is_library_bundle(app)))
    return false;

  unsigned instance = 0;
  unsigned version = 0;
  const std::string script =
      register_script_app(executor, home, &instance) +
      home_folders_data(&version) + folder_sort_assignment() + kCoreScript +
      (home ? kHomeScript : kLibraryScript);
  const bool ok = ScriptInjector::Eval(
      executor, script.c_str(),
      home ? "aniketos-folders-home.js" : "aniketos-folders-library.js");

  if (!ok)
    unregister_script_app(instance);
  else if (home)
    home_folders_synced(version);

  return ok;
}

void ConsoleMessage(const std::string &text) {
  if (!text.starts_with(kLogTag))
    return;

  if (text.starts_with(kFoldersClose)) {
    std::string running;
    int app_id = -1;
    if (Get_Running_App_TID(running, app_id) && app_id > 0)
      (void)sceLncUtilKillApp(static_cast<uint32_t>(app_id));
    return;
  }

  if (text.starts_with(kFoldersSync)) {
    sync_folders(payload_after(text, kFoldersSync));
    return;
  }

  if (text.starts_with(kSearchPoll)) {
    answer_search(payload_after(text, kSearchPoll));
    return;
  }

  if (text.starts_with(kSearchOpen)) {
    open_search(payload_after(text, kSearchOpen));
    return;
  }

  if (text.starts_with(kFoldersSort)) {
    remember_sort(payload_after(text, kFoldersSort));
    return;
  }

  if (text.starts_with(kFoldersSpaces)) {
    folder_note_spaces(payload_after(text, kFoldersSpaces));
    return;
  }

  if (text.starts_with(kFoldersReady)) {
    folders_active.store(true);
  } else if (text.starts_with(kFolderOptions)) {
    remember_folder_options(payload_after(text, kFolderOptions));
  }
}

}
