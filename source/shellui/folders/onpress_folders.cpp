/* Copyright (C) 2026 AniketosHEN */

#include "aniketos_shell/folders/folders.hpp"

#include "toolbox_i18n.hpp"
#include "onpress.hpp"

#include <cstddef>
#include <iterator>

namespace {

OnPressResult on_press_pick_new_folder(OnPressContext &ctx) {
  ctx.dirty = false;
  pick_new_folder();
  return OnPressResult::Consumed;
}

OnPressResult on_press_folder_slot(OnPressContext &ctx) {
  ctx.dirty = false;
  const FolderDraftView draft = folder_draft();
  if (!draft.active)
    return OnPressResult::EarlyReturn;
  if (folder_draft_commit())
    close_folder_pages(draft.edit ? 1 : 2);
  else
    notify("%s", toolbox_i18n::tr("home_menu.folder.failed"));
  return OnPressResult::Consumed;
}

constexpr OnPressExactEntry kExactHandlers[] = {
    {"id_folder_pick_new", on_press_pick_new_folder},
};

constexpr OnPressPrefixEntry kPrefixHandlers[] = {
    {kFolderSlotPrefix, on_press_folder_slot},
};

}

const OnPressExactEntry *onpress_folders_exact(size_t *count) {
  *count = std::size(kExactHandlers);
  return kExactHandlers;
}

const OnPressPrefixEntry *onpress_folders_prefix(size_t *count) {
  *count = std::size(kPrefixHandlers);
  return kPrefixHandlers;
}
