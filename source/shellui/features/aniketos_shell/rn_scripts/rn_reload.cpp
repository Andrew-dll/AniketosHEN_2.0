#include "aniketos_shell/rn_scripts/rn_reload.hpp"

#include "aniketos_shell/home/home_tabs.hpp"
#include "aniketos_ui/monotonic_clock.hpp"
#include "hooked_funcs.hpp"

static int64_t now_ms() {
  return static_cast<int64_t>(AniketosUI::MonotonicMs());
}

static std::atomic<int64_t> s_home_reload_due_ms{0};

void shellui_request_home_reload_after(int delay_ms) {
  s_home_reload_due_ms.store(now_ms() + delay_ms, std::memory_order_release);
}

static std::atomic<int64_t> s_home_started_ms{0};
static std::atomic<int64_t> s_control_center_started_ms{0};
static std::atomic<int64_t> s_overlay_started_ms{0};
static std::atomic<int64_t> s_hooks_published_ms{0};
static std::atomic<bool> s_startup_home_reload_applied{false};

void shellui_mark_home_reload_applied() {
  s_startup_home_reload_applied.store(true, std::memory_order_release);
}

bool shellui_home_reload_applied() {
  return s_startup_home_reload_applied.load(std::memory_order_acquire);
}

void shellui_note_home_start(void) {
  s_home_started_ms.store(now_ms(), std::memory_order_release);
}

void shellui_note_control_center_start(void) {
  s_control_center_started_ms.store(now_ms(), std::memory_order_release);
}

void shellui_note_overlay_start(void) {
  s_overlay_started_ms.store(now_ms(), std::memory_order_release);
}

void shellui_note_hooks_published(void) {
  s_startup_home_reload_applied.store(false, std::memory_order_release);
  s_hooks_published_ms.store(now_ms(), std::memory_order_release);
}

static bool settling(const std::atomic<int64_t> &started) {
  return rn_app_settling(now_ms(), started.load(std::memory_order_acquire),
                         s_hooks_published_ms.load(std::memory_order_acquire),
                         kRnAppSettleMs);
}

bool shellui_home_reload_held(std::atomic<bool> &pending) {
  int64_t due = s_home_reload_due_ms.load(std::memory_order_acquire);
  if (due != 0 && now_ms() >= due &&
      s_home_reload_due_ms.compare_exchange_strong(due, 0,
                                                   std::memory_order_acq_rel))
    pending.store(true, std::memory_order_release);
  if (!pending.load(std::memory_order_acquire))
    return true;
  if (s_home_started_ms.load(std::memory_order_acquire) == 0 &&
      HomeTabs::Ready())
    return false;
  return settling(s_home_started_ms);
}

static std::atomic<int64_t> s_presence_reload_due_ms{0};

static std::atomic<bool> s_presence_reload_home_too{false};

void shellui_request_presence_reload(int delay_ms, bool home_too) {
  if (home_too)
    s_presence_reload_home_too.store(true, std::memory_order_release);
  s_presence_reload_due_ms.store(now_ms() + delay_ms,
                                 std::memory_order_release);
}

static std::atomic<int64_t> s_overlay_reload_due_ms{0};

void shellui_request_overlay_reload(int delay_ms) {
  s_overlay_reload_due_ms.store(now_ms() + delay_ms, std::memory_order_release);
}

static bool poll_control_center_reload(void) {
  int64_t due = s_presence_reload_due_ms.load(std::memory_order_acquire);
  if (due == 0 || now_ms() < due)
    return false;
  if (settling(s_control_center_started_ms))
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

void shellui_poll_presence_reload(void) {
  if (poll_control_center_reload())
    return;
  int64_t due = s_overlay_reload_due_ms.load(std::memory_order_acquire);
  if (due == 0 || now_ms() < due || settling(s_overlay_started_ms))
    return;
  if (!s_overlay_reload_due_ms.compare_exchange_strong(
          due, 0, std::memory_order_acq_rel))
    return;
  if (s_overlay_started_ms.load(std::memory_order_acquire) >
      s_hooks_published_ms.load(std::memory_order_acquire))
    return;
  ReloadRNPSApp("NPXS40011");
}
