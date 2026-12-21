/* Copyright (C) 2026 AniketosHEN contributors */

#pragma once

#include "ipc.hpp"

namespace AniketosRuntime {

inline bool service_available(bool util, const char *feature) {
  (void)feature;
  return IPC_Client::getInstance(util).IsAvailable();
}

}
