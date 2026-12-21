/* Copyright (C) 2025 OnionHEN / LightningMods */

#include "hooked_funcs.hpp"
#include "ipc.hpp"
#include "shellui_types.hpp"

#include <pthread.h>

void *load_payload_thread(void *args) {
  auto *entry = static_cast<PayloadEntry *>(args);

  notify("notify.payload.loading", entry->path.c_str());
  IPC_Client &ipc = IPC_Client::getInstance(true);
  if (ipc.LaunchPayload(entry->shellui_path, entry->tid) !=
      IPC_Ret::NO_ERROR) {
    notify("notify.payload.launch_failed", entry->path.c_str(),
           entry->tid.c_str());
  }

  delete entry;
  pthread_exit(nullptr);
}
