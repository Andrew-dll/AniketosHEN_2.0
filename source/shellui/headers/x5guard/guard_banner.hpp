#pragma once

#include <string>

namespace X5Guard {

bool ShowBanner(const std::string &text);
void PrepareBanner();
std::string BannerPrefix();

void QueueAlertSound();
void PlayPendingAlertSound();

}
