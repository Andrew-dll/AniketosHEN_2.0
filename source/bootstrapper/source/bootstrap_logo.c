/* Copyright (C) 2026 OnionHEN / LightningMods */

#include "bootstrap_assets.h"

#include <aniketos/notify.h>

#include <dirent.h>
#include <stddef.h>

bool bootstrap_logo_recoloured(void) {
  DIR *logo_dir = opendir(ANIKETOS_LOGO_DIR);
  if (!logo_dir)
    return false;
  bool has_logo = false;
  const struct dirent *entry;
  while (!has_logo && (entry = readdir(logo_dir)) != NULL)
    has_logo = entry->d_name[0] != '.';
  closedir(logo_dir);
  return has_logo;
}
