/*
Copyright (C) 2026 ItsJokerZz

This program is free software; you can redistribute it and/or modify it
under the terms of the GNU General Public License as published by the
Free Software Foundation; either version 3, or (at your option) any
later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program; see the file COPYING. If not, see
<http://www.gnu.org/licenses/>.
*/

#include "aniketos_shell/system_ui/clock_sync.hpp"

#include "aniketos_ui/mono_reflect.hpp"
#include "hooked_funcs.hpp"
#include "toolbox_i18n.hpp"
#include "x5guard/diag.hpp"
#include <aniketos/settings.hpp>

#include <arpa/inet.h>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>
#include <sys/socket.h>
#include <unistd.h>

namespace ClockSync {
namespace {

namespace Reflect = AniketosUI::Reflect;

struct RtcDateTime {
  uint16_t year;
  uint16_t month;
  uint16_t day;
  uint16_t hour;
  uint16_t minute;
  uint16_t second;
  uint32_t microsecond;
};

struct RtcTick {
  uint64_t microseconds;
};

struct SyncResult {
  bool fake_clock;
  bool network_ok;
  int64_t unix_seconds;
};

constexpr int64_t kUnixToRtcSeconds = 62135596800LL;
constexpr uint64_t kRtcTicksPerSecond = 1000000ULL;
constexpr int64_t kSecondsPerDay = 86400;
constexpr int64_t kSecondsPerHour = 3600;
constexpr int64_t kSecondsPerMinute = 60;
constexpr int kAutoAttempts = 6;
constexpr int kRetrySeconds = 10;
constexpr int kFakeDateTimeSource = 1;
constexpr RtcDateTime kFakeDateTime{2025, 1, 1, 0, 0, 0, 0};
constexpr const char *kNtpServer = "216.239.35.0";
constexpr uint16_t kNtpPort = 123;
constexpr int kNtpWaitMs = 2000;
constexpr size_t kNtpPacketSize = 48;
constexpr uint8_t kNtpRequestHeader = 0x1b;
constexpr uint8_t kNtpModeMask = 0x07;
constexpr uint8_t kNtpServerMode = 4;
constexpr uint8_t kNtpLeapIndicatorMask = 0xc0;
constexpr uint8_t kNtpLeapUnsynchronized = 0xc0;
constexpr uint8_t kNtpUnsyncedStratum = 16;
constexpr size_t kNtpStratumOffset = 1;
constexpr size_t kNtpTransmitSecondsOffset = 40;
constexpr int64_t kNtpUnixOffset = 2208988800LL;
constexpr int64_t kNtpEraSpanSeconds = 1LL << 32;
constexpr int64_t kEarliestPlausibleUnix = 1700000000LL;
constexpr int64_t kLatestPlausibleUnix = 4102444800LL;

MonoClass *s_rtc = nullptr;
std::atomic<bool> s_busy{false};
std::mutex s_result_lock;
bool s_has_result = false;
bool s_discard_worker_result = false;
std::atomic<bool> s_announce_result{false};
SyncResult s_result{};

void notify_localized(const char *key, const char *fallback) {
  const char *text = toolbox_i18n::tr(key);
  notify("%s", std::strcmp(text, key) != 0 ? text : fallback);
}

void report_time_result(bool updated) {
  if (updated)
    notify_localized("notify.vsh.datetime.updated", "Time synced");
  else
    notify_localized("notify.vsh.datetime.failed", "Time update failed");
}

RtcDateTime rtc_datetime_from_unix(int64_t seconds) {
  int64_t days = seconds / kSecondsPerDay;
  int64_t rest = seconds % kSecondsPerDay;
  if (rest < 0) {
    rest += kSecondsPerDay;
    --days;
  }

  days += 719468;
  const int64_t era = (days >= 0 ? days : days - 146096) / 146097;
  const int64_t day_of_era = days - era * 146097;
  const int64_t year_of_era =
      (day_of_era - day_of_era / 1460 + day_of_era / 36524 -
       day_of_era / 146096) /
      365;
  const int64_t day_of_year =
      day_of_era - (365 * year_of_era + year_of_era / 4 - year_of_era / 100);
  const int64_t shifted_month = (5 * day_of_year + 2) / 153;
  const int64_t month =
      shifted_month < 10 ? shifted_month + 3 : shifted_month - 9;
  const int64_t year = year_of_era + era * 400 + (month <= 2);
  const int64_t day = day_of_year - (153 * shifted_month + 2) / 5 + 1;

  return {static_cast<uint16_t>(year),
          static_cast<uint16_t>(month),
          static_cast<uint16_t>(day),
          static_cast<uint16_t>(rest / kSecondsPerHour),
          static_cast<uint16_t>((rest % kSecondsPerHour) / kSecondsPerMinute),
          static_cast<uint16_t>(rest % kSecondsPerMinute),
          0};
}

bool invoke_int_method(MonoMethod *method, void **arguments, int &result) {
  if (!method || !mono_runtime_invoke || !mono_object_unbox)
    return false;
  MonoObject *exception = nullptr;
  MonoObject *value =
      mono_runtime_invoke(method, nullptr, arguments, &exception);
  if (exception || !value)
    return false;
  result = *static_cast<int *>(mono_object_unbox(value));
  return true;
}

bool set_local_time(RtcDateTime time) {
  int result = -1;
  void *arguments[1] = {&time};
  return invoke_int_method(
             Reflect::DeclaredMethod(s_rtc, "RtcSetCurrentClockLocalTime", 1),
             arguments, result) &&
         result >= 0;
}

bool set_network_time(int64_t unix_seconds) {
  RtcTick utc{static_cast<uint64_t>(unix_seconds + kUnixToRtcSeconds) *
              kRtcTicksPerSecond};
  RtcTick local{};
  void *arguments[2] = {&utc, &local};
  int result = -1;
  if (!invoke_int_method(
          Reflect::DeclaredMethod(s_rtc, "RtcConvertUtcToLocalTime", 2),
          arguments, result) ||
      result < 0 || !local.microseconds) {
    void *tick_arguments[1] = {&utc};
    int tick_result = -1;
    return invoke_int_method(
               Reflect::DeclaredMethod(s_rtc, "RtcSetCurrentTick", 1),
               tick_arguments, tick_result) &&
           tick_result >= 0;
  }
  const int64_t local_unix_seconds =
      static_cast<int64_t>(local.microseconds / kRtcTicksPerSecond) -
      kUnixToRtcSeconds;
  return set_local_time(rtc_datetime_from_unix(local_unix_seconds));
}

bool query_ntp_time(int64_t &unix_seconds) {
  const int socket_fd = socket(AF_INET, SOCK_DGRAM, 0);
  if (socket_fd < 0)
    return false;

  sockaddr_in address{};
  address.sin_family = AF_INET;
  address.sin_port = htons(kNtpPort);

  uint8_t packet[kNtpPacketSize]{};
  packet[0] = kNtpRequestHeader;

  const bool sent =
      inet_pton(AF_INET, kNtpServer, &address.sin_addr) == 1 &&
      connect(socket_fd, reinterpret_cast<sockaddr *>(&address),
              sizeof(address)) == 0 &&
      send(socket_fd, packet, sizeof(packet), 0) ==
          static_cast<ssize_t>(sizeof(packet));

  pollfd waiting{socket_fd, POLLIN, 0};
  const bool received =
      sent && poll(&waiting, 1, kNtpWaitMs) == 1 &&
      (waiting.revents & POLLIN) != 0 &&
      recv(socket_fd, packet, sizeof(packet), 0) ==
          static_cast<ssize_t>(sizeof(packet));

  close(socket_fd);

  if (!received || (packet[0] & kNtpModeMask) != kNtpServerMode ||
      (packet[0] & kNtpLeapIndicatorMask) == kNtpLeapUnsynchronized ||
      packet[kNtpStratumOffset] == 0 ||
      packet[kNtpStratumOffset] >= kNtpUnsyncedStratum)
    return false;

  uint32_t ntp_seconds = 0;
  std::memcpy(&ntp_seconds, packet + kNtpTransmitSecondsOffset,
              sizeof(ntp_seconds));
  ntp_seconds = ntohl(ntp_seconds);

  int64_t candidate = static_cast<int64_t>(ntp_seconds) - kNtpUnixOffset;
  if (candidate < kEarliestPlausibleUnix)
    candidate += kNtpEraSpanSeconds;
  if (candidate <= kEarliestPlausibleUnix ||
      candidate >= kLatestPlausibleUnix)
    return false;

  unix_seconds = candidate;
  return true;
}

void finish_sync(SyncResult result) {
  std::lock_guard<std::mutex> lock(s_result_lock);
  if (s_discard_worker_result) {
    s_discard_worker_result = false;
  } else {
    s_result = result;
    s_has_result = true;
  }
  s_busy.store(false, std::memory_order_release);
}

void *sync_worker(void *argument) {
  const int attempts = static_cast<int>(reinterpret_cast<intptr_t>(argument));
  int64_t unix_seconds = 0;
  for (int attempt = 0; attempt < attempts; ++attempt) {
    if (query_ntp_time(unix_seconds)) {
      finish_sync({false, true, unix_seconds});
      return nullptr;
    }
    if (attempt + 1 < attempts)
      sleep(kRetrySeconds);
  }
  finish_sync({false, false, 0});
  return nullptr;
}

void request_sync(int attempts, bool announce) {
  if (g_settings.datetime_source == kFakeDateTimeSource) {
    std::lock_guard<std::mutex> lock(s_result_lock);
    s_result = {true, false, 0};
    s_has_result = true;
    s_announce_result.store(announce, std::memory_order_release);
    s_discard_worker_result =
        s_busy.load(std::memory_order_acquire);
    return;
  }
  if (s_busy.exchange(true, std::memory_order_acq_rel)) {
    if (announce) {
      std::lock_guard<std::mutex> lock(s_result_lock);
      s_discard_worker_result = false;
      s_announce_result.store(true, std::memory_order_release);
    }
    return;
  }
  s_announce_result.store(announce, std::memory_order_release);
  {
    std::lock_guard<std::mutex> lock(s_result_lock);
    s_discard_worker_result = false;
  }
  pthread_t thread{};
  if (pthread_create(&thread, nullptr, sync_worker,
                     reinterpret_cast<void *>(
                         static_cast<intptr_t>(attempts))) != 0) {
    finish_sync({false, false, 0});
    return;
  }
  pthread_detach(thread);
}

}

void Install() {
  X5Guard::Diag::Scope scope("ClockSync");
  MonoImage *image = getDLLimage("Sce.Vsh.ShellUI.Legacy.dll");
  s_rtc = image ? mono_class_from_name(image, "Sce.Vsh.ShellUI.Settings.Rtc",
                                       "RtcWrapper")
                : nullptr;
  X5Guard::Diag::Note(
      X5Guard::Diag::Kind::Class,
      "Sce.Vsh.ShellUI.Settings.Rtc.RtcWrapper", s_rtc != nullptr,
      !image       ? "Sce.Vsh.ShellUI.Legacy.dll not loaded"
      : !s_rtc     ? "RtcWrapper class missing"
                   : "");
}

void StartAuto() {
  if (g_settings.datetime_auto)
    request_sync(kAutoAttempts, false);
}

void RequestSync() { request_sync(1, true); }

void Tick() {
  SyncResult result{};
  bool announce = false;
  {
    std::lock_guard<std::mutex> lock(s_result_lock);
    if (!s_has_result)
      return;
    result = s_result;
    s_has_result = false;
    announce = s_announce_result.exchange(false, std::memory_order_acq_rel);
  }
  const bool fake_source =
      g_settings.datetime_source == kFakeDateTimeSource;
  if (result.fake_clock != fake_source) {
    if (announce)
      report_time_result(false);
    return;
  }
  if (!s_rtc) {
    if (announce)
      report_time_result(false);
    return;
  }
  if (result.fake_clock) {
    const bool updated = set_local_time(kFakeDateTime);
    if (announce)
      report_time_result(updated);
    return;
  }
  if (!result.network_ok) {
    if (announce)
      notify_localized("notify.vsh.datetime.network_failed",
                       "No time server");
    return;
  }
  const bool updated = set_network_time(result.unix_seconds);
  if (announce)
    report_time_result(updated);
}

}
