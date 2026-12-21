#include "cheats/sync/cheat_sync_service.hpp"

#include "cheats/cheat_repository.hpp"
#include "cheats/runtime.h"
#include "cheats/sync/cheat_catalog_registry.hpp"
#include "cheats/sync/cheat_mirror_factory.hpp"
#include "cheats/sync/http_transport_ps5.hpp"
#include "util_language.h"
#include <aniketos/notify.h>

#include <pthread.h>
#include <sys/statvfs.h>

#include <memory>
#include <mutex>
#include <string>
#include <utility>

namespace aniketos::cheats::sync {
namespace {

struct FlattenCancelBridge {
  SyncCancelFn should_cancel;
  void *user;
};

int flatten_cancel_bridge(void *user) {
  const auto *bridge = static_cast<const FlattenCancelBridge *>(user);
  return bridge && bridge->should_cancel && bridge->should_cancel(bridge->user)
             ? 1
             : 0;
}

SyncStatus flatten_existing(const char *root,
                            CheatSyncEngine::InstallProgressFn progress,
                            void *progress_user, SyncCancelFn should_cancel,
                            void *cancel_user) {
  CheatRepository::ensureCheatsDir();
  FlattenCancelBridge cancel_bridge{should_cancel, cancel_user};
  const int result = CheatRepository::flattenInstallTree(
      root ? root : "", progress, progress_user,
      should_cancel ? flatten_cancel_bridge : nullptr,
      should_cancel ? &cancel_bridge : nullptr);
  if (result == ANIKETOS_CHEAT_FLATTEN_CANCELLED) {
    return SyncStatus::Cancelled;
  }
  return result == ANIKETOS_CHEAT_FLATTEN_OK ? SyncStatus::Ok : SyncStatus::Io;
}

bool enough_free_space(const char *path, unsigned long long min_bytes) {
  struct statvfs st {};
  if (!path || statvfs(path, &st) != 0) {
    return true;
  }
  const unsigned long long available =
      static_cast<unsigned long long>(st.f_bavail) *
      static_cast<unsigned long long>(st.f_frsize);
  return available >= min_bytes;
}

struct WorkerArg {
  CheatSyncService *service;
  aniketos::Settings settings;
  std::string catalog_id;
  std::string mirror_override;
  uint32_t task_id;
};

void *worker_thunk(void *raw) {
  std::unique_ptr<WorkerArg> arg(static_cast<WorkerArg *>(raw));
  arg->service->worker(arg->settings, std::move(arg->catalog_id),
                       std::move(arg->mirror_override), arg->task_id);
  return nullptr;
}

void on_sync_progress(const char *phase, size_t completed, size_t total,
                      void *user) {
  auto *service = static_cast<CheatSyncService *>(user);
  if (!service) {
    return;
  }
  int percent = -1;
  if (total > 0) {
    const unsigned long long scaled =
        (static_cast<unsigned long long>(completed) * 100ull) / total;
    percent = static_cast<int>(scaled > 100ull ? 100ull : scaled);
  }
  service->noteProgress(phase ? phase : "", percent, completed, total);
}

bool should_cancel_sync(void *user) {
  auto *service = static_cast<CheatSyncService *>(user);
  return service && service->cancellationRequested();
}

}

CheatSyncService &CheatSyncService::instance() {
  static CheatSyncService service;
  return service;
}

CheatSyncService::CheatSyncService() = default;
CheatSyncService::~CheatSyncService() = default;

void CheatSyncService::setHttpTransportForTest(IHttpTransport *http) {
  std::lock_guard<std::mutex> lock(mu_);
  test_http_ = http;
}

IHttpTransport &CheatSyncService::httpTransport() {
  std::lock_guard<std::mutex> lock(mu_);
  if (test_http_) {
    return *test_http_;
  }
  static Ps5HttpTransport http;
  return http;
}

CheatSyncStatus CheatSyncService::status() const {
  std::lock_guard<std::mutex> lock(mu_);
  return status_;
}

bool CheatSyncService::cancel(uint32_t task_id) {
  {
    std::lock_guard<std::mutex> lock(mu_);
    if (!running_ || cancel_requested_ || task_id == 0 ||
        task_id != status_.task_id) {
      return false;
    }
    cancel_requested_ = true;
    status_.phase = "cancel";
    status_.progress_percent = -1;
  }
  aniketos_notify_debug("notify.cheats.sync.cancelling");
  return true;
}

bool CheatSyncService::cancellationRequested() const {
  std::lock_guard<std::mutex> lock(mu_);
  return cancel_requested_;
}

void CheatSyncService::noteProgress(const char *phase, int percent,
                                    size_t completed, size_t total) {
  std::lock_guard<std::mutex> lock(mu_);
  if (!running_ || cancel_requested_) {
    return;
  }
  if (phase && phase[0]) {
    status_.phase = phase;
  }
  status_.progress_percent = percent;
  status_.completed = completed;
  status_.total = total;
}

CheatSyncService::StartResult
CheatSyncService::start(const aniketos::Settings &settings, const char *catalog_id,
                        const char *mirror_override, uint32_t *task_id) {
  std::lock_guard<std::mutex> lock(mu_);
  if (running_) {
    if (task_id) {
      *task_id = status_.task_id;
    }
    return StartResult::AlreadyRunning;
  }
  if (!enough_free_space(ANIKETOS_DATA_ROOT, 256ull * 1024ull * 1024ull)) {
    status_ = {};
    status_.state = CheatSyncStatus::State::Error;
    status_.error = "no_space";
    if (task_id) {
      *task_id = 0;
    }
    return StartResult::Rejected;
  }

  next_task_id_ = next_task_id_ >= 0x7fffffffu ? 1 : next_task_id_ + 1;
  const uint32_t started_task_id = next_task_id_;
  running_ = true;
  cancel_requested_ = false;
  status_ = {};
  status_.state = CheatSyncStatus::State::Running;
  status_.task_id = started_task_id;
  status_.phase = "start";
  status_.progress_percent = 0;
  status_.catalog_id = catalog_id ? catalog_id : "";

  if (task_id) {
    *task_id = started_task_id;
  }
  std::unique_ptr<WorkerArg> arg(new WorkerArg{
      this, settings, status_.catalog_id,
      mirror_override ? mirror_override : "", started_task_id});
  pthread_t tid;
  if (pthread_create(&tid, nullptr, worker_thunk, arg.get()) != 0) {
    running_ = false;
    cancel_requested_ = false;
    status_ = {};
    status_.state = CheatSyncStatus::State::Error;
    status_.error = "thread";
    if (task_id) {
      *task_id = 0;
    }
    return StartResult::Rejected;
  }
  arg.release();
  pthread_detach(tid);
  return StartResult::Started;
}

void CheatSyncService::worker(aniketos::Settings settings, std::string catalog_id,
                              std::string mirror_override, uint32_t task_id) {
  const ICheatCatalog *catalog = CheatCatalogRegistry::find(
      catalog_id.empty() ? nullptr : catalog_id.c_str());
  CheatSyncStatus done;
  done.task_id = task_id;
  if (!catalog) {
    done.state = CheatSyncStatus::State::Error;
    done.error = "unknown_catalog";
    aniketos_notify(true, "notify.cheats.sync.error", done.error.c_str());
    std::lock_guard<std::mutex> lock(mu_);
    status_ = done;
    running_ = false;
    cancel_requested_ = false;
    return;
  }

  CheatMirrorPref pref = static_cast<CheatMirrorPref>(settings.cheats_mirror);
  if (!mirror_override.empty()) {
    pref = CheatMirrorFactory::parsePref(mirror_override.c_str(), pref);
  }

  const int system_lang = util_cached_system_language();
  CheatMirrorPick pick =
      CheatMirrorFactory::create(pref, settings.ui_lang, system_lang);

  aniketos_notify(true, "notify.cheats.sync.start", pick.primary->name());

  CheatSyncEngine engine(httpTransport(), flatten_existing);
  engine.setProgressHandler(on_sync_progress, this);
  engine.setCancelHandler(should_cancel_sync, this);
  CheatSyncEngine::Result result =
      engine.run(*catalog, *pick.primary, pick.fallback.get(), ANIKETOS_DATA_ROOT);

  done.catalog_id = catalog->id();
  done.mirror = result.used_mirror;
  done.url = result.url;
  {
    std::lock_guard<std::mutex> lock(mu_);
    if (result.status == SyncStatus::Ok && cancel_requested_) {
      result.status = SyncStatus::Cancelled;
    }

    if (result.status == SyncStatus::Cancelled) {
      done.state = CheatSyncStatus::State::Idle;
    } else if (result.status == SyncStatus::Ok) {
      done.state = CheatSyncStatus::State::Ok;
    } else {
      done.state = CheatSyncStatus::State::Error;
      done.error = result.error.empty() ? "sync_failed" : result.error;
    }

    status_ = done;
    running_ = false;
    cancel_requested_ = false;
  }

  if (result.status == SyncStatus::Cancelled) {
    aniketos_notify_debug("notify.cheats.sync.cancelled");
  } else if (result.status == SyncStatus::Ok) {
    aniketos_notify(true, "notify.cheats.sync.ok", catalog->id());
  } else if (result.status == SyncStatus::Clock) {
    aniketos_notify(true, "notify.cheats.sync.clock");
  } else {
    aniketos_notify(true, "notify.cheats.sync.error", done.error.c_str());
  }
}

}
