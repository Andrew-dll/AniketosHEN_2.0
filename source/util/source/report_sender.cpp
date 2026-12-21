/* Copyright (C) 2026 OnionHEN / LightningMods */

#include "report_sender.hpp"

#include "cheats/sync/http_transport_ps5.hpp"
#include "update/update_service.hpp"
#include "x5guard_diag_send.hpp"

#include <aniketos/boot_safety.h>
#include <aniketos/distribution.h>
#include <aniketos/fs.h>
#include <aniketos/notify.h>
#include <aniketos/ready.h>
#include <aniketos/report.h>
#include <aniketos/settings.hpp>
#include <aniketos/version.h>

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <dirent.h>
#include <fcntl.h>
#include <mutex>
#include <pthread.h>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

extern "C" {
int sceUserServiceGetLoginUserIdList(int32_t *list);
int sceUserServiceGetUserName(int user_id, char *name, size_t size);
int sceKernelOpenEventFlag(intptr_t *event_flag, const char *name);
int sceKernelPollEventFlag(intptr_t event_flag, uint64_t bits,
                           unsigned int wait_mode, uint64_t *result);
int sceKernelCloseEventFlag(intptr_t event_flag);
}

#ifndef ANIKETOS_REPORT_URL
#define ANIKETOS_REPORT_URL ""
#endif

namespace {

using aniketos::cheats::sync::HttpRequest;
using aniketos::cheats::sync::Ps5HttpTransport;
using aniketos::cheats::sync::SyncStatus;

constexpr const char *kReportUrl = ANIKETOS_REPORT_URL;
constexpr int kMaxSendsPerSession = 4;
constexpr long long kMaxAgeSeconds = 30ll * 24 * 3600;
constexpr unsigned kRetryAfterSeconds = 600;

constexpr const char *kDaemonCrashOffset =
    ANIKETOS_REPORT_DIR "/.daemon_crash_offset";
constexpr const char *kShellUiReported =
    ANIKETOS_REPORT_DIR "/.shellui_marker_reported";

constexpr const char *kDiagReportPath =
    ANIKETOS_DIST_DATA_ROOT "/x5guard_diag.json";
constexpr const char *kDiagLogPath = ANIKETOS_DIST_DATA_ROOT "/x5guard_diag.log";
constexpr const char *kDiagKind = "x5guard-diag";
constexpr std::size_t kDiagHeaderRoom = 256;
constexpr std::size_t kDiagJsonRoom =
    ANIKETOS_REPORT_MAX_BYTES - kDiagHeaderRoom - 32;
constexpr std::size_t kDiagLogBytes = 3000;
constexpr std::size_t kDiagReportMaxBytes = 1u << 20;
constexpr int kMaxDiagSendsPerSession = 3;

constexpr std::size_t kUtilCrashLogTail = 3000;
constexpr std::size_t kDaemonCrashLogTail = 4000;
constexpr std::size_t kShellUiLogTail = 4000;

constexpr int kBootstrapDoneWaitSeconds = 30 * 60;
constexpr uint64_t kEventFlagPollAny = 2;
constexpr uint64_t kSystemStateMask = 0xffff;
constexpr uint64_t kSystemStateWorking = 1000;

long long read_number(const char *path) {
  const int fd = open(path, O_RDONLY | O_NOFOLLOW);
  if (fd < 0)
    return -1;
  char text[32] = {};
  const ssize_t length = read(fd, text, sizeof(text) - 1);
  close(fd);
  return length > 0 ? std::strtoll(text, nullptr, 10) : -1;
}

void write_number(const char *path, long long value) {
  char text[32];
  const int n = std::snprintf(text, sizeof(text), "%lld\n", value);
  if (n > 0 && mkdir_tree(ANIKETOS_REPORT_DIR))
    (void)write_file_atomic(path, text, static_cast<size_t>(n));
}

long long file_size(const char *path) {
  struct stat st {};
  return lstat(path, &st) == 0 && S_ISREG(st.st_mode)
             ? static_cast<long long>(st.st_size)
             : -1;
}

void report_with_tail(const char *kind, const char *intro, const char *label,
                      const char *path, std::size_t tail_bytes,
                      const char *second_label = nullptr,
                      const char *second_path = nullptr) {
  std::vector<char> body(ANIKETOS_REPORT_MAX_BYTES, '\0');
  std::snprintf(body.data(), body.size(), "%s\n", intro);
  aniketos_report_append_tail(body.data(), body.size(), label, path,
                              tail_bytes);
  if (second_label && second_path)
    aniketos_report_append_tail(body.data(), body.size(), second_label,
                                second_path, tail_bytes);
  (void)aniketos_report_write(ANIKETOS_REPORT_DIR, kind, ANIKETOSHEN_VERSION,
                              body.data());
}

std::string url_host(const char *url) {
  const char *host = std::strstr(url, "://");
  if (!host)
    return {};
  host += 3;
  const std::size_t length = std::strcspn(host, ":/?#");
  return std::string(host, length);
}

std::vector<std::string> local_user_names() {
  std::vector<std::string> names;
  int32_t ids[4] = {-1, -1, -1, -1};
  if (sceUserServiceGetLoginUserIdList(ids) != 0)
    return names;
  for (const int32_t id : ids) {
    if (id < 0)
      continue;
    char name[64] = {};
    if (sceUserServiceGetUserName(id, name, sizeof(name)) == 0 && name[0])
      names.emplace_back(name);
  }
  return names;
}

std::vector<std::string> pending_reports() {
  std::vector<std::string> names;
  DIR *dir = opendir(ANIKETOS_REPORT_DIR);
  if (!dir)
    return names;
  while (dirent *entry = readdir(dir)) {
    if (aniketos_report_is_file_name(entry->d_name))
      names.emplace_back(entry->d_name);
  }
  closedir(dir);
  std::sort(names.begin(), names.end());
  return names;
}

std::mutex g_send_lock;

enum class SendResult { Sent, Dropped, Kept, Stop };

SendResult send_one(Ps5HttpTransport &http, const std::string &host,
                    const std::string &name,
                    const std::vector<const char *> &words) {
  const std::string path = std::string(ANIKETOS_REPORT_DIR "/") + name;
  struct stat st {};
  if (lstat(path.c_str(), &st) != 0 || !S_ISREG(st.st_mode))
    return SendResult::Dropped;
  if (static_cast<long long>(std::time(nullptr)) -
          static_cast<long long>(st.st_mtime) >
      kMaxAgeSeconds) {
    unlink(path.c_str());
    return SendResult::Dropped;
  }
  std::vector<char> text(ANIKETOS_REPORT_MAX_BYTES);
  std::size_t text_length = 0;
  const AniketosReportRead state =
      aniketos_report_read(path.c_str(), text.data(), &text_length);
  if (state == ANIKETOS_REPORT_READ_FAILED)
    return SendResult::Kept;
  if (state != ANIKETOS_REPORT_READ_OK) {
    unlink(path.c_str());
    return SendResult::Dropped;
  }

  std::vector<char> body(text_length + 64);
  const std::size_t length = aniketos_report_sanitize(
      text.data(), text_length, body.data(), body.size(), words.data());

  HttpRequest req;
  req.url = kReportUrl;
  req.method = "POST";
  req.content_type = "text/plain; charset=utf-8";
  req.user_agent = ANIKETOS_DIST_NAME "/" ANIKETOSHEN_VERSION;
  req.host_allow = host.c_str();
  req.body = body.data();
  req.body_len = length;
  req.timeout_ms = 15000;
  req.max_body_bytes = 4096;
  const SyncStatus status =
      http.perform(req, [](const void *, std::size_t) { return SyncStatus::Ok; });
  if (status == SyncStatus::Ok) {
    unlink(path.c_str());
    return SendResult::Sent;
  }
  return SendResult::Stop;
}

bool send_pending() {
  if (!kReportUrl[0])
    return true;
  aniketos::Settings settings{};
  (void)aniketos::settings_load(&settings);
  if (!settings.reports_send)
    return true;
  std::lock_guard<std::mutex> hold(g_send_lock);
  const std::vector<std::string> names = pending_reports();
  if (names.empty())
    return true;

  const std::string host = url_host(kReportUrl);
  const std::vector<std::string> users = local_user_names();
  std::vector<const char *> words;
  for (const std::string &user : users)
    words.push_back(user.c_str());
  words.push_back(nullptr);

  Ps5HttpTransport http;
  int sent = 0;
  for (const std::string &name : names) {
    if (sent >= kMaxSendsPerSession)
      break;
    const SendResult result = send_one(http, host, name, words);
    if (result == SendResult::Stop)
      return false;
    sent += result == SendResult::Sent;
  }
  return true;
}

std::atomic<bool> g_diag_busy{false};
std::atomic<int> g_diag_sends{0};

void *diag_send_thread(void *) {
  SendResult result = SendResult::Dropped;
  {
    std::lock_guard<std::mutex> hold(g_send_lock);
    std::string newest;
    const std::string suffix = std::string("-") + kDiagKind + ".txt";
    for (const std::string &name : pending_reports())
      if (name.size() > suffix.size() &&
          name.compare(name.size() - suffix.size(), suffix.size(), suffix) == 0)
        newest = name;
    if (!newest.empty()) {
      const std::vector<std::string> users = local_user_names();
      std::vector<const char *> words;
      for (const std::string &user : users)
        words.push_back(user.c_str());
      words.push_back(nullptr);
      Ps5HttpTransport http;
      result = send_one(http, url_host(kReportUrl), newest, words);
    }
  }
  const bool sent =
      result == SendResult::Sent || result == SendResult::Dropped;
  aniketos_notify(true, sent ? "notify.x5guard.diag.sent"
                             : "notify.x5guard.diag.kept");
  g_diag_busy = false;
  return nullptr;
}

bool system_working() {
  static intptr_t flag = -1;
  if (flag < 0 && sceKernelOpenEventFlag(&flag, "SceSystemStateMgrInfo") < 0) {
    flag = -1;
    return false;
  }
  uint64_t pattern = 0;
  if (sceKernelPollEventFlag(flag, UINT64_MAX, kEventFlagPollAny, &pattern) <
      0) {
    (void)sceKernelCloseEventFlag(flag);
    flag = -1;
    return false;
  }
  return (pattern & kSystemStateMask) == kSystemStateWorking;
}

void wait_second_watching_power(bool *was_working) {
  if (system_working()) {
    *was_working = true;
  } else if (*was_working) {
    *was_working = false;
    (void)aniketos_boot_guard_mark_ended(ANIKETOS_BOOT_STATE_PATH);
  }
  sleep(1);
}

void *sender_thread(void *) {
  bool was_working = false;
  int waited = 0;
  for (; waited < kBootstrapDoneWaitSeconds &&
         !aniketos_ready_is_set(ANIKETOS_FLAG_BOOTSTRAP_DONE);
       ++waited)
    wait_second_watching_power(&was_working);
  for (int i = 0; i < ANIKETOS_BOOT_RUNNING_AFTER_SECONDS; ++i)
    wait_second_watching_power(&was_working);
  (void)aniketos_boot_guard_mark_running(ANIKETOS_BOOT_STATE_PATH);
  aniketos::update::finish_update_attempt();
  if (!send_pending()) {
    sleep(kRetryAfterSeconds);
    (void)send_pending();
  }
  return nullptr;
}

}

void report_collect_previous_session() {
  if (file_size(ANIKETOS_DIST_UTIL_CRASH_LOG_PATH) > 0)
    report_with_tail("util-crash",
                     "The util service crashed in the previous session.",
                     "util crash log", ANIKETOS_DIST_UTIL_CRASH_LOG_PATH,
                     kUtilCrashLogTail, "util log",
                     ANIKETOS_DIST_UTIL_LOG_PATH);

  const long long size = file_size(ANIKETOS_DIST_CRASH_LOG_PATH);
  const long long stored = read_number(kDaemonCrashOffset);
  if (size >= 0) {
    const long long reported = stored < 0 ? size : stored > size ? 0 : stored;
    if (size > reported) {
      const size_t fresh = static_cast<size_t>(std::min<long long>(
          size - reported, static_cast<long long>(kDaemonCrashLogTail)));
      report_with_tail("daemon-crash",
                       "The " ANIKETOS_DIST_NAME " daemon crashed in an "
                       "earlier session.",
                       "daemon crash log", ANIKETOS_DIST_CRASH_LOG_PATH, fresh);
    }
    if (size != stored)
      write_number(kDaemonCrashOffset, size);
  }

  struct stat st {};
  if (lstat(ANIKETOS_DIST_JS_PENDING_PATH, &st) == 0 &&
      read_number(kShellUiReported) != static_cast<long long>(st.st_mtime)) {
    report_with_tail("shellui-crash",
                     "ShellUI stopped while the Home script was being "
                     "injected.",
                     "shellui log", ANIKETOS_DIST_SHELLUI_LOG_PATH,
                     kShellUiLogTail);
    write_number(kShellUiReported, static_cast<long long>(st.st_mtime));
  }
}

void report_sender_start() {
  pthread_t thread = nullptr;
  if (pthread_create(&thread, nullptr, sender_thread, nullptr) == 0)
    pthread_detach(thread);
}

std::string read_diag_report() {
  std::string json;
  if (FILE *file = std::fopen(kDiagReportPath, "r")) {
    char buffer[4096];
    while (json.size() < kDiagReportMaxBytes) {
      const std::size_t wanted =
          std::min(sizeof(buffer), kDiagReportMaxBytes - json.size());
      const std::size_t got = std::fread(buffer, 1, wanted, file);
      if (got == 0)
        break;
      json.append(buffer, got);
    }
    std::fclose(file);
  }
  return json;
}

const char *report_send_x5guard_diag() {
  aniketos::Settings settings{};
  (void)aniketos::settings_load(&settings);
  if (!kReportUrl[0] || !settings.x5guard_diag_send)
    return "off";
  if (g_diag_sends >= kMaxDiagSendsPerSession)
    return "limit";
  if (g_diag_busy.exchange(true))
    return "busy";
  const aniketos::x5guard_diag::Sent sent =
      aniketos::x5guard_diag::ForReport(read_diag_report(), kDiagJsonRoom);
  std::string text = sent.summary;
  if (!sent.json.empty())
    text += "== x5guard_diag.json ==\n" + sent.json + "\n";
  std::vector<char> body(ANIKETOS_REPORT_MAX_BYTES, '\0');
  std::snprintf(body.data(), body.size(), "%s", text.c_str());
  if (text.size() < ANIKETOS_REPORT_MAX_BYTES - kDiagHeaderRoom - 256) {
    const std::size_t left =
        ANIKETOS_REPORT_MAX_BYTES - kDiagHeaderRoom - text.size();
    aniketos_report_append_tail(body.data(), body.size(), "x5guard_diag.log",
                                kDiagLogPath, std::min(kDiagLogBytes, left - 64));
  }
  if (!aniketos_report_write(ANIKETOS_REPORT_DIR, kDiagKind, ANIKETOSHEN_VERSION,
                             body.data())) {
    g_diag_busy = false;
    return "failed";
  }
  ++g_diag_sends;
  pthread_t thread = nullptr;
  if (pthread_create(&thread, nullptr, diag_send_thread, nullptr) != 0) {
    g_diag_busy = false;
    return "failed";
  }
  pthread_detach(thread);
  return "queued";
}
