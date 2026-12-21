/*
Copyright (C) 2025 etaHEN / LightningMods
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

#pragma once

#include <string>
#include <vector>

struct MonoObject;
struct GamePadData;
namespace ps5ui {
struct Node;
}

bool home_folders_active();

enum class FolderUri { NotOurs, Done, OpenRename, OpenPick, OpenEdit };
enum class FolderMenuStep { None, Start, Drop };

struct FolderOption {
  std::string id;
  std::string label;
  std::string url;
};

struct FolderSummary {
  std::string name;
  std::vector<std::string> titles;
  std::string space;
};

struct FolderDraftView {
  bool active = false;
  int slot = -1;
  std::string folder;
  std::string added;
  std::vector<std::string> titles;
  bool edit = false;
};

inline constexpr char kFolderPickPrefix[] = "id_folder_pick_";
inline constexpr char kFolderSortPage[] = "id_folder_sort_page";
inline constexpr char kFolderSortFile[] = "folder_sort_";
inline constexpr char kFolderSlotPrefix[] = "id_folder_slot_";
inline constexpr char kScriptGlobal[] =
    "(typeof globalThis !== \"undefined\" ? globalThis : this)";

std::string folder_title_space(const std::string &title);
std::vector<FolderOption> folder_options(const std::string &title);
FolderUri handle_folder_uri(const std::string &uri);
FolderMenuStep folder_menu_step(const std::string &title,
                                std::string *folder_title);
void remember_folder_options(const std::string &title);
std::vector<FolderSummary> folder_list();
bool folder_create_named(const std::string &name);
bool folder_rename_index(int index, const std::string &name);
bool folder_delete_index(int index);
bool folder_move(int index, int delta);
bool folder_move_title(int index, int slot, int delta);
bool folder_remove_title_at(int index, int slot);
bool folder_add_title(int index, const std::string &title);
void request_folder_name_keyboard(bool rename, int index);
void pick_new_folder();
void folder_draft_begin(int slot);
FolderDraftView folder_draft();
int folder_draft_swap(int slot, int delta);
bool folder_draft_commit();
void close_folder_pages(int pages);
void request_search_keyboard(const std::string &current);
int take_search_result(std::string &text);
void run_pending_folder_edit();
std::string folder_icon(const std::vector<std::string> &titles);
std::string title_icon_path(const std::string &title);
void folder_note_spaces(const std::string &text);
bool folder_matches_pick(const FolderSummary &folder);
void folder_icons_prune(const std::vector<std::string> &keep);
std::string home_folders_data(unsigned *version = nullptr);
std::string home_folders_update(unsigned instance, unsigned seen,
                                unsigned *version, std::string *state_out);
void home_folders_commit_state(unsigned instance, const std::string &state);
void home_folders_synced(unsigned version);
bool close_settings_page();
bool settings_page_open();
bool folder_sort_model(ps5ui::Node &model,
                       const char *root_id = kFolderSortPage);
std::string folder_pick_xml(const char *root_id);
void folder_sort_bind_page(MonoObject *page);
void folder_sort_release_page(MonoObject *page);
bool folder_sort_filter_pad(GamePadData &data);
bool folder_sort_debug_page_pending();

namespace Folders {

bool Enabled();
void AdoptOrReleaseApps();
void ArmApp(MonoObject *executor, const std::string &app, bool home);
bool InjectApp(MonoObject *executor, const std::string &app, bool home);
void ConsoleMessage(const std::string &text);
void OpenSettingsPage(const std::string &resource);
bool ServePendingRootXml(std::string &xml);
std::string FolderSortResourceXml(const std::string &resource);

}
