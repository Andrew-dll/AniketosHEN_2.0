/* Copyright (C) 2026 OnionHEN / LightningMods */

#include "app_lifecycle_runtime.hpp"

#include "daemon_ops.hpp"
#include "ds4_service.hpp"
#include "kbm_service.hpp"
#include "sprx_plugin_manager_runtime.hpp"

#include <aniketos/app_lifecycle.hpp>

#include <cstdint>
#include <string_view>
#include <sys/types.h>
#include <utility>

namespace aniketos::daemon::app_lifecycle {
namespace {

class AppJailbreakSubscriber final : public aniketos::lifecycle::ISubscriber {
public:
  int priority() const noexcept override { return 10; }

  bool on_event(const aniketos::lifecycle::Event &event) noexcept override {
    const char *title_id = event.app.title_id.c_str();
    switch (event.type) {
    case aniketos::lifecycle::EventType::BigAppStarted:
      return app_jailbreak_on_big_app_started(event.app.pid, event.app.app_id,
                                              title_id);
    case aniketos::lifecycle::EventType::BigAppExited:
      return app_jailbreak_on_big_app_exited(event.app.pid, event.app.app_id,
                                             title_id);
    }
    return false;
  }
};

class SprxSubscriber final : public aniketos::lifecycle::ISubscriber {
public:
  int priority() const noexcept override { return 7; }

  bool on_event(const aniketos::lifecycle::Event &event) noexcept override {
    switch (event.type) {
    case aniketos::lifecycle::EventType::BigAppStarted:
      sprx_plugins::on_big_app_started(event.app.pid, event.app.app_id,
                                       event.app.title_id);
      break;
    case aniketos::lifecycle::EventType::BigAppExited:
      sprx_plugins::on_big_app_exited(event.app.pid, event.app.app_id,
                                      event.app.title_id);
      break;
    }
    return true;
  }
};

struct Runtime {
  AppJailbreakSubscriber app_jailbreak;
  SprxSubscriber sprx;
  aniketos::lifecycle::Dispatcher dispatcher;

  Runtime() : dispatcher(32) {
    (void)dispatcher.subscribe(app_jailbreak);
    (void)dispatcher.subscribe(sprx);
    (void)dispatcher.subscribe(aniketos::daemon::kbm::subscriber());
    (void)dispatcher.subscribe(aniketos::daemon::ds4::subscriber());
  }
};

Runtime &runtime() {
  static Runtime instance;
  return instance;
}

bool publish(aniketos::lifecycle::EventType type, pid_t pid, uint32_t app_id,
             std::string_view title_id) {
  aniketos::lifecycle::Event event;
  event.type = type;
  event.app.pid = pid;
  event.app.app_id = app_id;
  event.app.title_id = title_id;
  return runtime().dispatcher.publish(std::move(event));
}

}

bool start() { return runtime().dispatcher.start(); }

void stop() { runtime().dispatcher.stop(); }

bool publish_big_app_started(pid_t pid, uint32_t app_id,
                             std::string_view title_id) {
  return publish(aniketos::lifecycle::EventType::BigAppStarted, pid, app_id,
                 title_id);
}

bool publish_big_app_exited(pid_t pid, uint32_t app_id,
                            std::string_view title_id) {
  return publish(aniketos::lifecycle::EventType::BigAppExited, pid, app_id,
                 title_id);
}

}
