#pragma once

#include <atomic>
#include <cstdint>

constexpr int64_t kRnAppSettleMs = 4000;

inline bool rn_app_settling(int64_t now_ms, int64_t started_ms,
                            int64_t hooks_ms, int64_t settle_ms) {
  const int64_t since = started_ms != 0 ? started_ms : hooks_ms;
  return since != 0 && now_ms - since < settle_ms;
}

void shellui_request_home_reload_after(int delay_ms);
void shellui_mark_home_reload_applied();
bool shellui_home_reload_applied();
void shellui_note_home_start();
void shellui_note_control_center_start();
void shellui_note_overlay_start();
void shellui_note_hooks_published();
bool shellui_home_reload_held(std::atomic<bool> &pending);
void shellui_request_presence_reload(int delay_ms, bool home_too);
void shellui_request_overlay_reload(int delay_ms);
void shellui_poll_presence_reload();
