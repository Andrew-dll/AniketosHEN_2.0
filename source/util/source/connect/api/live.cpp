#include "api_common.hpp"
#include "cheats/sync/cheat_sync_service.hpp"
#include "connect/bridge.hpp"
#include "update/launcher_service.hpp"
#include "update/update_service.hpp"

#include <cstdint>
#include <pthread.h>
#include <string>
#include <unistd.h>
#include <utility>

namespace web::api {
namespace {

void push_event(const char *event, uint32_t task_id, cJSON *payload,
                std::string &last) {
  if (!task_id) {
    cJSON_Delete(payload);
    return;
  }
  std::string text = onion_cjson::print_owned(payload);
  if (text == last)
    return;
  sse_broadcast(event, text);
  last = std::move(text);
}

void *ticker(void *) {
  std::string last_task;
  std::string last_update;
  std::string last_launcher;
  std::string last_cheats;
  for (;;) {
    sleep(1);
    if (sse_stream_count() <= 0) {
      last_task.clear();
      last_update.clear();
      last_launcher.clear();
      last_cheats.clear();
      continue;
    }
    if (bridge_connected()) {
      if (cJSON *telemetry = read_telemetry(nullptr, 900))
        sse_broadcast("telemetry", onion_cjson::print_owned(telemetry));
    }
    const auto task = aniketos::payload_center::Service::instance().status();
    push_event("task", task.task_id, task_json(task), last_task);
    const auto update = aniketos::update::Service::instance().status();
    push_event("update", update.task_id, update_json(update), last_update);
    const auto launcher = aniketos::launcher::Service::instance().status();
    push_event("launcher", launcher.task_id, launcher_json(launcher), last_launcher);
    const auto cheats = aniketos::cheats::sync::CheatSyncService::instance().status();
    push_event("cheats", cheats.task_id, cheats_json(cheats), last_cheats);
  }
  return nullptr;
}

}

void start_live_events() {
  static bool started = false;
  if (started)
    return;
  pthread_t thread;
  if (pthread_create(&thread, nullptr, ticker, nullptr) != 0)
    return;
  pthread_detach(thread);
  started = true;
}

}
