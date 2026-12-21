#include "x5guard/diag.hpp"

#include "aniketos_shell/core/console_exports.hpp"
#include "aniketos_shell/hardware/firmware_version.hpp"
#include "shellui_types.hpp"
#include "x5guard/diag_table.hpp"
#include "x5guard/diag_tick.hpp"
#include "ipc.hpp"

#include <aniketos/distribution.h>
#include <aniketos/version.h>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <mutex>
#include <pthread.h>
#include <string>

namespace X5Guard::Diag {

namespace {

constexpr const char *kReportPath =
    ANIKETOS_DIST_USER_DATA_ROOT "/x5guard_diag.json";
constexpr const char *kSentPath =
    ANIKETOS_DIST_USER_DATA_ROOT "/x5guard_diag.sent";
constexpr int64_t kFirstReportMs = 45 * 1000;
constexpr int64_t kReportEveryMs = 30 * 1000;
constexpr size_t kMaxSignatureBytes = 256u << 10;

int64_t MonotonicMs() {
  timespec ts{};
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return static_cast<int64_t>(ts.tv_sec) * 1000 + ts.tv_nsec / 1000000;
}

const int64_t s_loaded_ms = MonotonicMs();

thread_local const char *t_component = nullptr;
thread_local int t_probing = 0;

std::mutex s_lock;
Table::Store s_store;
std::atomic<unsigned> s_changes{0};

std::mutex s_report_lock;
std::atomic<bool> s_writing{false};

std::mutex s_send_lock;
std::string s_send_signature;
bool s_send_due = false;

std::string ReadSentSignature() {
  std::string text;
  if (FILE *file = std::fopen(kSentPath, "r")) {
    char buffer[4096];
    while (text.size() < kMaxSignatureBytes) {
      const size_t remaining = kMaxSignatureBytes - text.size();
      const size_t want =
          remaining < sizeof(buffer) ? remaining : sizeof(buffer);
      const size_t got = std::fread(buffer, 1, want, file);
      if (got == 0)
        break;
      text.append(buffer, got);
    }
    std::fclose(file);
  }
  return text;
}

void WriteSentSignature(const std::string &signature) {
  if (FILE *file = std::fopen(kSentPath, "w")) {
    std::fwrite(signature.data(), 1, signature.size(), file);
    std::fclose(file);
  }
}

const Table::Context &ConsoleContext() {
  static const Table::Context context = [] {
    Table::Context out;
    out.hen = ANIKETOSHEN_VERSION;
    OrbisKernelSwVersion firmware{};
    if (AniketosShell::Firmware::Read(firmware))
      out.firmware = AniketosShell::Firmware::Short(firmware);
    char model[128]{};
    if (sceKernelGetHwModelName && sceKernelGetHwModelName(model) == 0) {
      model[sizeof(model) - 1] = '\0';
      out.model = Table::Clean(model, 64);
    }
    return out;
  }();
  return context;
}

std::string WriteReportSnapshot(std::string *signature) {
  std::lock_guard<std::mutex> writing(s_report_lock);
  Table::Store copy;
  {
    std::lock_guard<std::mutex> hold(s_lock);
    copy = s_store;
  }
  Table::Context context = ConsoleContext();
  context.uptime_s = (MonotonicMs() - s_loaded_ms) / 1000;
  const std::string json = copy.ReportJson(context);

  const std::string temp = std::string(kReportPath) + ".tmp";
  FILE *file = std::fopen(temp.c_str(), "w");
  bool written =
      file && std::fwrite(json.data(), 1, json.size(), file) == json.size();
  if (file && std::fclose(file) != 0)
    written = false;
  if (!written || std::rename(temp.c_str(), kReportPath) != 0) {
    std::remove(temp.c_str());
    return {};
  }
  if (signature)
    *signature = copy.MissingSignature();
  return kReportPath;
}

void *ReportWorker(void *) {
  std::string signature;
  if (!WriteReportSnapshot(&signature).empty() && !signature.empty() &&
      signature != ReadSentSignature()) {
    std::lock_guard<std::mutex> hold(s_send_lock);
    s_send_signature = signature;
    s_send_due = true;
  }
  s_writing.store(false);
  return nullptr;
}

void SendQueuedReport() {
  std::string signature;
  {
    std::lock_guard<std::mutex> hold(s_send_lock);
    if (!s_send_due)
      return;
    s_send_due = false;
    signature = s_send_signature;
  }
#ifdef ANIKETOS_REPORT_URL
  const bool relay = ANIKETOS_REPORT_URL[0] != '\0';
#else
  const bool relay = false;
#endif
  if (!relay || !g_settings.x5guard_diag_send)
    return;
  std::string state;
  const bool sent = IPC_Client::getInstance(true).IPCSendCommand(
      BREW_UTIL_SEND_X5GUARD_DIAG, state);
  if (sent && state == "queued")
    WriteSentSignature(signature);
}

}

Scope::Scope(const char *component) : previous_(t_component) {
  t_component = component;
}

Scope::~Scope() { t_component = previous_; }

const char *Component() { return t_component ? t_component : "unscoped"; }

Probe::Probe() { ++t_probing; }

Probe::~Probe() { --t_probing; }

bool Note(Kind kind, const char *what, bool ok, const std::string &detail,
          const char *component) {
  if (!ok && t_probing > 0)
    return false;
  const std::string name =
      Table::Clean(component ? component : Component(), Table::kMaxName);
  const std::string target = Table::Clean(what ? what : "");
  const std::string evidence = ok ? std::string() : Table::Clean(detail);
  const int64_t at = MonotonicMs() - s_loaded_ms;
  {
    std::lock_guard<std::mutex> hold(s_lock);
    (void)s_store.Note(name, kind, target, ok, evidence, at);
  }
  if (ok)
    return true;
  s_changes.fetch_add(1, std::memory_order_relaxed);
  return false;
}

void FeatureOff(const char *component, const std::string &reason) {
  const std::string name =
      Table::Clean(component ? component : Component(), Table::kMaxName);
  const std::string why = Table::Clean(reason);
  Table::Off off;
  {
    std::lock_guard<std::mutex> hold(s_lock);
    off = s_store.FeatureOff(name, why);
  }
  if (off == Table::Off::Known)
    return;
  s_changes.fetch_add(1, std::memory_order_relaxed);
}

std::string WriteReport() { return WriteReportSnapshot(nullptr); }

unsigned Hits() {
  std::lock_guard<std::mutex> hold(s_lock);
  return s_store.Hits();
}

unsigned Misses() {
  std::lock_guard<std::mutex> hold(s_lock);
  return s_store.Misses();
}

std::string MissingComponents() {
  std::lock_guard<std::mutex> hold(s_lock);
  return s_store.MissingComponents();
}

void Tick() {
  SendQueuedReport();
  static int64_t s_due_ms = 0;
  static bool s_reported = false;
  static unsigned s_reported_changes = 0;
  const unsigned changes = s_changes.load(std::memory_order_relaxed);
  if (s_reported && changes == s_reported_changes)
    return;
  const int64_t now = MonotonicMs();
  if (s_due_ms == 0) {
    s_due_ms = now + kFirstReportMs;
    return;
  }
  if (now < s_due_ms || s_writing.exchange(true))
    return;
  s_due_ms = now + kReportEveryMs;
  pthread_t thread{};
  if (pthread_create(&thread, nullptr, ReportWorker, nullptr) != 0) {
    s_writing.store(false);
    return;
  }
  s_reported = true;
  s_reported_changes = changes;
  pthread_detach(thread);
}

}
