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

#include "aniketos_shell/home/title_info.hpp"
#include "ps5_settings_ui.hpp"
#include "toolbox_i18n.hpp"

#include <cstddef>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace {

std::string folder_games(const std::vector<std::string> &titles) {
  constexpr size_t kShownTitleCount = 4;
  std::string text = toolbox_i18n::format(
      titles.size() == 1 ? "folders.game_count_one" : "folders.game_count_many",
      static_cast<int>(titles.size()));

  for (size_t i = 0; i < titles.size() && i < kShownTitleCount; ++i)
    text += (i > 0 ? ", " : " · ") + titles[i];

  if (titles.size() > kShownTitleCount)
    text += " +" + std::to_string(titles.size() - kShownTitleCount);

  return text;
}

std::string appmeta_icon(const std::string &title) {
  const std::string found = title_icon_path(title);
  return found.empty() ? "/user/appmeta/" + title + "/icon0.png" : found;
}

std::string title_name(const std::string &title) {
  static std::mutex cache_mutex;
  static std::map<std::string, std::string> names;

  std::lock_guard<std::mutex> lock(cache_mutex);
  const auto found = names.find(title);
  if (found != names.end())
    return found->second;

  std::string name = AniketosShell::TitleInfo::ReadName(title);
  if (name.empty())
    name = title;
  names.emplace(title, name);
  return name;
}

}

std::string folder_pick_xml(const char *root_id) {
  const std::vector<FolderSummary> folders = folder_list();
  ps5ui::Page page(root_id, toolbox_i18n::tr("folders.pick_title"));

  page.button(std::string(kFolderPickPrefix) + "new",
              toolbox_i18n::tr("folders.pick_new"));

  std::vector<size_t> matching_indices;
  for (size_t i = 0; i < folders.size(); ++i)
    if (folder_matches_pick(folders[i]))
      matching_indices.push_back(i);

  if (!matching_indices.empty())
    page.label("id_folder_existing",
               toolbox_i18n::tr("folders.pick_existing"));

  for (size_t index : matching_indices)
    page.link(kFolderPickPrefix + std::to_string(index), folders[index].name,
              kFolderSortFile + std::to_string(index) + ".xml",
              folder_games(folders[index].titles));

  return page.build();
}

bool folder_sort_model(ps5ui::Node &model, const char *root_id) {
  const FolderDraftView draft = folder_draft();
  ps5ui::Page page(root_id ? root_id : kFolderSortPage,
                   toolbox_i18n::tr(draft.edit ? "folders.edit_title"
                                               : "folders.pick_existing"));

  if (!draft.active) {
    page.label("id_folder_draft_none", toolbox_i18n::tr("folders.draft_none"));
    model = page.root();
    return true;
  }

  for (size_t i = 0; i < draft.titles.size(); ++i) {
    const std::string &title = draft.titles[i];
    std::string subtitle = title;
    if (title == draft.added)
      subtitle += toolbox_i18n::tr("folders.added_suffix");

    page.button(kFolderSlotPrefix + std::to_string(i), title_name(title),
                subtitle, std::nullopt, appmeta_icon(title));
  }

  model = page.root();
  return true;
}
