/* Copyright (C) 2026 OnionHEN / LightningMods */
#pragma once

#include <aniketos/app_lifecycle.hpp>

#include <mutex>

namespace aniketos::daemon {

std::mutex &inject_mutex();

}

namespace aniketos::daemon::kbm {

aniketos::lifecycle::ISubscriber &subscriber();

void request_reload();

}
