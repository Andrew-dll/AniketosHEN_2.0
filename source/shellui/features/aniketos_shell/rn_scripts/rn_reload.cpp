#include "aniketos_shell/rn_scripts/rn_reload.hpp"

#include "aniketos_shell/home/home_tabs.hpp"
#include "aniketos_ui/monotonic_clock.hpp"
#include "hooked_funcs.hpp"

#include <atomic>

namespace {

constexpr int64_t kAppReloadSpacingMs = 1500;

int64_t now_ms() {
  return static_cast<int64_t>(AniketosUI::MonotonicMs());
}

std::atomic<int64_t> s_home_reload_due_ms{0};
std::atomic<int64_t> s_home_reload_requested_ms{0};
std::atomic<bool> s_home_reload_pending{false};
std::atomic<int64_t> s_last_reload_ms{0};
std::atomic<int64_t> s_home_started_ms{0};
std::atomic<int64_t> s_control_center_started_ms{0};
std::atomic<int64_t> s_overlay_started_ms{0};
std::atomic<int64_t> s_hooks_published_ms{0};
std::atomic<int64_t> s_presence_reload_due_ms{0};
std::atomic<bool> s_presence_reload_home_too{false};
std::atomic<int64_t> s_overlay_reload_due_ms{0};

bool reload_spacing_ok(int64_t now) {
  const int64_t last = s_last_reload_ms.load(std::memory_order_acquire);
  return last == 0 || now - last >= kAppReloadSpacingMs;
}

bool settling(const std::atomic<int64_t> &started) {
  return rn_app_settling(now_ms(), started.load(std::memory_order_acquire),
                         s_hooks_published_ms.load(std::memory_order_acquire),
                         kRnAppSettleMs);
}

bool home_reload_held() {
  const int64_t now = now_ms();
  int64_t due = s_home_reload_due_ms.load(std::memory_order_acquire);
  if (due != 0 && now >= due &&
      s_home_reload_due_ms.compare_exchange_strong(due, 0,
                                                   std::memory_order_acq_rel)) {
    s_home_reload_requested_ms.store(now, std::memory_order_release);
    s_home_reload_pending.store(true, std::memory_order_release);
  }
  if (!s_home_reload_pending.load(std::memory_order_acquire))
    return true;
  const int64_t started = s_home_started_ms.load(std::memory_order_acquire);
  const int64_t requested =
      s_home_reload_requested_ms.load(std::memory_order_acquire);
  if (started != 0 &&
      started > s_hooks_published_ms.load(std::memory_order_acquire) &&
      requested != 0 && started > requested) {
    s_home_reload_pending.store(false, std::memory_order_release);
    return true;
  }
  if (started == 0 && HomeTabs::Ready())
    return false;
  return settling(s_home_started_ms) || !reload_spacing_ok(now);
}

bool poll_control_center_reload() {
  const int64_t now = now_ms();
  int64_t due = s_presence_reload_due_ms.load(std::memory_order_acquire);
  if (due == 0 || now < due)
    return false;
  if (settling(s_control_center_started_ms) || !reload_spacing_ok(now))
    return false;
  if (!s_presence_reload_due_ms.compare_exchange_strong(
          due, 0, std::memory_order_acq_rel))
    return false;
  const bool home =
      s_presence_reload_home_too.exchange(false, std::memory_order_acq_rel);
  if (home)
    shellui_request_home_reload();
  if (s_control_center_started_ms.load(std::memory_order_acquire) >
      s_hooks_published_ms.load(std::memory_order_acquire))
    return true;
  ReloadRNPSApp("NPXS40003");
  return true;
}

}

void shellui_request_home_reload_after(int delay_ms) {
  s_home_reload_due_ms.store(now_ms() + delay_ms, std::memory_order_release);
}

void shellui_note_home_reload_requested() {
  s_home_reload_requested_ms.store(now_ms(), std::memory_order_release);
}

void shellui_note_app_reload() {
  s_last_reload_ms.store(now_ms(), std::memory_order_release);
}

bool shellui_home_ui_stable(int64_t settle_ms) {
  if (s_home_reload_pending.load(std::memory_order_acquire))
    return false;
  int64_t since = s_home_started_ms.load(std::memory_order_acquire);
  if (since == 0)
    since = s_hooks_published_ms.load(std::memory_order_acquire);
  return since == 0 || now_ms() - since >= settle_ms;
}

void shellui_request_home_reload() {
  shellui_note_home_reload_requested();
  s_home_reload_pending.store(true, std::memory_order_release);
}

void shellui_poll_home_reload() {
  if (home_reload_held())
    return;
  if (!s_home_reload_pending.exchange(false, std::memory_order_acq_rel))
    return;
  ReloadRNPSApp("NPXS40002");
}

void shellui_note_home_start() {
  s_home_started_ms.store(now_ms(), std::memory_order_release);
}

void shellui_note_control_center_start() {
  s_control_center_started_ms.store(now_ms(), std::memory_order_release);
}

void shellui_note_overlay_start() {
  s_overlay_started_ms.store(now_ms(), std::memory_order_release);
}

void shellui_note_hooks_published() {
  s_hooks_published_ms.store(now_ms(), std::memory_order_release);
}

void shellui_request_presence_reload(int delay_ms, bool home_too) {
  if (home_too)
    s_presence_reload_home_too.store(true, std::memory_order_release);
  s_presence_reload_due_ms.store(now_ms() + delay_ms,
                                 std::memory_order_release);
}

void shellui_request_overlay_reload(int delay_ms) {
  s_overlay_reload_due_ms.store(now_ms() + delay_ms, std::memory_order_release);
}

void shellui_poll_presence_reload() {
  if (poll_control_center_reload())
    return;
  const int64_t now = now_ms();
  int64_t due = s_overlay_reload_due_ms.load(std::memory_order_acquire);
  if (due == 0 || now < due || settling(s_overlay_started_ms) ||
      !reload_spacing_ok(now))
    return;
  if (!s_overlay_reload_due_ms.compare_exchange_strong(
          due, 0, std::memory_order_acq_rel))
    return;
  if (s_overlay_started_ms.load(std::memory_order_acquire) >
      s_hooks_published_ms.load(std::memory_order_acquire))
    return;
  ReloadRNPSApp("NPXS40011");
}
