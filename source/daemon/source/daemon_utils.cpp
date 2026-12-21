/* Copyright (C) 2025 OnionHEN / LightningMods */

#include "daemon_ops.hpp"

extern "C" {
int sceSystemServiceGetAppIdOfRunningBigApp();
int sceSystemServiceGetAppTitleId(int app_id, char *title_id);
}

bool Get_Running_App_TID(std::string &title_id, int &app_id) {
  app_id = sceSystemServiceGetAppIdOfRunningBigApp();
  if (app_id < 0) {
    return false;
  }

  char title_id_buffer[255] = {};
  if (sceSystemServiceGetAppTitleId(app_id, title_id_buffer) != 0) {
    return false;
  }

  title_id = title_id_buffer;
  return true;
}
