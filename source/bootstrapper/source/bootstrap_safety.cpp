/* Copyright (C) 2026 OnionHEN / LightningMods */

#include "bootstrap_safety.h"

#include <aniketos/distribution.h>
#include <aniketos/fs.h>
#include <aniketos/notify.h>
#include <aniketos/report.h>
#include <aniketos/version.h>

#include <cstdarg>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>

namespace {

constexpr uint32_t kKstuffMaxFirmware = 0x13600000u;

constexpr size_t kNoticeMax = 3;
constexpr size_t kNoticeBytes = 320;
char s_notices[kNoticeMax][kNoticeBytes];
size_t s_notice_count = 0;

struct LogTail {
  const char *label;
  const char *path;
  size_t bytes;
};

constexpr LogTail kTails[] = {
    {"daemon log", ANIKETOS_DIST_LOG_PATH, 2600},
    {"daemon crash log", ANIKETOS_DIST_CRASH_LOG_PATH, 1200},
    {"util log", ANIKETOS_DIST_UTIL_LOG_PATH, 1600},
    {"util crash log", ANIKETOS_DIST_UTIL_CRASH_LOG_PATH, 1000},
    {"shellui log", ANIKETOS_DIST_SHELLUI_LOG_PATH, 2600},
    {"migration log", ANIKETOS_DIST_DATA_ROOT "/" ANIKETOS_DIST_MIGRATION_LOG,
     600},
};

const char *level_effect(aniketos_boot_level level) {
  switch (level) {
  case ANIKETOS_BOOT_SAFE:
    return "data import, auto-start payloads and a custom kstuff.elf skipped";
  case ANIKETOS_BOOT_MINIMAL:
    return "as safe, and kstuff not loaded";
  case ANIKETOS_BOOT_RECOVERY:
    return "as minimal, and the daemon not started (nothing injected into "
           "ShellUI)";
  case ANIKETOS_BOOT_NORMAL:
  default:
    return "everything enabled";
  }
}

void show_notice(const char *text, const char *id) {
  aniketos_notify_rich("notify.brand", text, ANIKETOS_NOTIFY_ICON_PATH,
                       "download", id);
}

void report_unfinished_start(const AniketosBootGuard &guard,
                             const char *firmware_text) {
  constexpr size_t kBodyBytes = ANIKETOS_REPORT_MAX_BYTES;
  char *body = static_cast<char *>(std::malloc(kBodyBytes));
  if (!body)
    return;

  std::snprintf(
      body, kBodyBytes,
      "The previous start (level %s) did not finish: the console "
      "restarted before the stack had been up for %d s (kernel panic, "
      "crash or power loss).\n"
      "This start: level %s (%s).\n"
      "firmware: %s\n"
      "The logs below may end before the failed start: it can stop before "
      "it writes anything.\n",
      aniketos_boot_level_name(guard.previous),
      ANIKETOS_BOOT_RUNNING_AFTER_SECONDS,
      aniketos_boot_level_name(guard.level), level_effect(guard.level),
      firmware_text && firmware_text[0] ? firmware_text : "unknown");

  if (guard.previous_began_uptime >= 0) {
    const size_t used = std::strlen(body);
    const long long ago =
        static_cast<long long>(std::time(nullptr)) - guard.previous_began_time;
    std::snprintf(body + used, kBodyBytes - used,
                  "The failed start began at [%lld] (console uptime, as "
                  "the log lines), %lld min before this start: lines "
                  "before it are from earlier starts or console "
                  "sessions.\n",
                  guard.previous_began_uptime, ago / 60);
  }

  const size_t used = std::strlen(body);
  if (guard.previous_step[0])
    std::snprintf(body + used, kBodyBytes - used,
                  "Last step the failed start reached: %s (at [%lld]).\n",
                  guard.previous_step, guard.previous_step_uptime);
  else
    std::snprintf(body + used, kBodyBytes - used,
                  "The failed start recorded no step (it stopped before "
                  "launching anything, or an older build ran it).\n");

  for (const LogTail &tail : kTails)
    aniketos_report_append_tail(body, kBodyBytes, tail.label, tail.path,
                                tail.bytes);
  bootstrap_report("boot-unfinished", body);
  std::free(body);
}

}

bool bootstrap_safety_lock(void) {
  if (aniketos_instance_lock_acquire(ANIKETOS_BOOT_LOCK_PATH) !=
      ANIKETOS_INSTANCE_LOCK_BUSY)
    return true;
  if (if_exists(ANIKETOS_NOTIFY_ICON_PATH))
    show_notice(ANIKETOS_DIST_NAME " is already starting. Please wait for it to "
                "finish.",
                "588193134");
  return false;
}

bool bootstrap_kstuff_too_new(uint32_t firmware_version) {
  if ((firmware_version & 0xffff0000u) <= kKstuffMaxFirmware)
    return false;
  if (if_exists(ANIKETOS_NOTIFY_ICON_PATH))
    show_notice("kstuff was not loaded: this firmware is newer than the "
                "built-in kstuff supports. Games that need kstuff will not "
                "start.",
                "588193135");
  return true;
}

void bootstrap_report(const char *kind, const char *body) {
  (void)aniketos_report_write(ANIKETOS_REPORT_DIR, kind, ANIKETOSHEN_VERSION,
                              body);
}

aniketos_boot_level bootstrap_safety_begin(const char *firmware_text) {
  AniketosBootGuard guard{};
  (void)aniketos_boot_guard_begin(ANIKETOS_BOOT_STATE_PATH,
                                  ANIKETOS_BOOT_SESSION_PATH, &guard);

  const bool cut_short = guard.previous_unfinished && guard.previous_rebooted;
  if (cut_short)
    report_unfinished_start(guard, firmware_text);

  if (guard.level != ANIKETOS_BOOT_NORMAL) {
    char text[kNoticeBytes];
    std::snprintf(text, sizeof(text),
                  "%sStarted in %s mode: %s. It returns to normal after starts "
                  "that finish.",
                  cut_short ? "The last start did not finish (the console "
                              "restarted). "
                            : "",
                  aniketos_boot_level_name(guard.level),
                  level_effect(guard.level));
    bootstrap_safety_notice(text);
  }
  return guard.level;
}

void bootstrap_safety_notice(const char *text) {
  if (!text || !text[0] || s_notice_count >= kNoticeMax)
    return;
  std::snprintf(s_notices[s_notice_count++], kNoticeBytes, "%s", text);
}

void bootstrap_safety_flush(bool icon_ready) {
  static const char *const kIds[kNoticeMax] = {"588193131", "588193132",
                                               "588193133"};
  if (icon_ready) {
    for (size_t i = 0; i < s_notice_count; ++i)
      show_notice(s_notices[i], kIds[i]);
  }
  s_notice_count = 0;
}

void bootstrap_step(const char *format, ...) {
  char step[ANIKETOS_BOOT_STEP_MAX];
  va_list args;
  va_start(args, format);
  std::vsnprintf(step, sizeof(step), format, args);
  va_end(args);
  (void)aniketos_boot_guard_mark_step(ANIKETOS_BOOT_STATE_PATH, step);
}
