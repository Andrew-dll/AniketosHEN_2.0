#include "x5guard/guard.hpp"

#include "shellui_types.hpp"
#include "toolbox_i18n.hpp"
#include "x5guard/guard_banner.hpp"
#include "x5guard/guard_policy.hpp"

#include <atomic>
#include <cstdint>
#include <ctime>
#include <mutex>
#include <string>

namespace X5Guard {

namespace {

std::mutex s_lock;
Policy::RateLimit s_limit;
std::atomic<unsigned> s_count{0};
std::string s_last;

int64_t NowMs() {
  timespec ts{};
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return int64_t(ts.tv_sec) * 1000 + ts.tv_nsec / 1000000;
}

}

bool Enabled(Shield shield) {
  switch (shield) {
  case Shield::PsnBlocker:
    return g_settings.x5guard_psn_blocker;
  }
  return false;
}

void Report(Shield, const char *event, const std::string &raw_detail) {
  const char *const name = event ? event : "";
  const std::string detail = Policy::Clean(raw_detail);
  const bool silent = Policy::Silent(name);
  const bool alerts = g_settings.x5guard_alerts;
  std::string banner;
  const int64_t now_ms = NowMs();
  {
    std::lock_guard<std::mutex> hold(s_lock);
    s_count.fetch_add(1, std::memory_order_relaxed);
    if (!silent) {
      s_last = Policy::Label(name, detail);
      const std::string text = Policy::BannerText(
          BannerPrefix(), toolbox_i18n::tr("x5guard.banner_fmt"),
          Policy::BannerName(name, detail));
      if (alerts && s_limit.Allow(std::string(name) + "|" + detail, now_ms))
        banner = text;
    }
  }
  if (!banner.empty() && ShowBanner(banner))
    QueueAlertSound();
}

unsigned BlockedCount() { return s_count.load(); }

std::string LastBlocked() {
  std::lock_guard<std::mutex> hold(s_lock);
  return s_last;
}

}
