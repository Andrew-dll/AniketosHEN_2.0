#include "connect_page.hpp"
#include "remote/remote_bridge.hpp"
#include "remote/shellmenu_remote.hpp"
#include "remote/toolbox_remote.hpp"
#include "remote_internal.hpp"
#include "x5guard/diag.hpp"

#include <cstddef>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <utility>

namespace RemoteBridge {
namespace {

constexpr size_t kMaxQueuedJobs = 16;

struct QueuedJob {
  uint32_t link = 0;
  uint32_t id = 0;
  RemoteFn fn = nullptr;
  std::string args;
  uint64_t deadline_ms = 0;
};

struct JobQueue {
  std::mutex mutex;
  std::deque<QueuedJob> jobs;
};

JobQueue g_queue;
bool g_registered = false;

}

namespace detail {

bool queue_push(uint32_t link, uint32_t id, RemoteFn fn, std::string args,
                uint64_t deadline_ms) {
  std::lock_guard<std::mutex> lock(g_queue.mutex);
  if (g_queue.jobs.size() >= kMaxQueuedJobs)
    return false;
  g_queue.jobs.push_back({link, id, fn, std::move(args), deadline_ms});
  return true;
}

void queue_clear() {
  std::lock_guard<std::mutex> lock(g_queue.mutex);
  g_queue.jobs.clear();
}

}

void Tick() {
  X5Guard::Diag::Scope scope("RemoteBridge");
  if (!g_registered) {
    g_registered = true;
    remote_register("telemetry", detail::telemetry_op, false);
    remote_register("identity", detail::identity_op, true);
    detail::apps_register();
    detail::trophies_register();
    detail::packages_register();
    detail::look_register();
    toolbox_remote_register();
    connect_presence_register();
    shellmenu_remote_register();
    (void)detail::start_threads();
  }

  detail::approval_tick();
  detail::look_remote_tick();

  QueuedJob job;
  {
    std::unique_lock<std::mutex> lock(g_queue.mutex, std::try_to_lock);
    if (!lock)
      return;
    const uint64_t now = detail::now_ms();
    while (!g_queue.jobs.empty() && g_queue.jobs.front().deadline_ms <= now)
      g_queue.jobs.pop_front();
    if (g_queue.jobs.empty())
      return;
    job = std::move(g_queue.jobs.front());
    g_queue.jobs.pop_front();
  }

  std::string result;
  std::string code;
  const bool ok = job.fn(job.args, result, code);
  if (!ok && code == "retry") {
    std::lock_guard<std::mutex> lock(g_queue.mutex);
    g_queue.jobs.push_front(std::move(job));
    return;
  }
  detail::reply(job.link, job.id, ok, ok ? result : code);
}

}
