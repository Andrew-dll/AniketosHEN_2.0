/* Copyright (C) 2026 OnionHEN / LightningMods */

#include "kbm_service.hpp"

#include "game_agent_host.hpp"

#include <aniketos/distribution.h>
#include <aniketos/fps_formula.hpp>
#include <aniketos/fs.h>
#include <aniketos/inject_stage.h>
#include <aniketos/kbm_store.hpp>
#include <aniketos/proc_query.h>

#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <memory>
#include <mutex>
#include <pthread.h>
#include <string>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

extern "C" {
bool Inject_Toolbox(int pid, uint8_t *elf, aniketos_inject_stage *stage_out);
extern const uint8_t kbm_agent_elf_start[];
extern const int kbm_agent_elf_size;
}

namespace aniketos::daemon {

std::mutex &inject_mutex() {
  static std::mutex mutex;
  return mutex;
}

namespace kbm {
namespace {

namespace store = ::aniketos::kbm;
using store::ControlPage;

constexpr int kPollIntervalMs = 250;
constexpr int kPadLoadTimeoutMs = 90 * 1000;
constexpr int kStartupSettleMs = 5 * 1000;
constexpr int kAgentPageTimeoutMs = 10 * 1000;
constexpr time_t kCrashWindowSeconds = 30;
constexpr const char *kKbmDisabledMarker = ANIKETOS_DIST_DATA_ROOT "/no_kbm";

struct Game {
  pid_t pid = -1;
  std::string title_id;
};

std::mutex s_game_mutex;
std::condition_variable s_game_changed;
Game s_current_game;
uint32_t s_game_generation = 0;
bool s_session_pending = false;
pid_t s_injected_pid = -1;
std::string s_injected_title;
time_t s_injected_at = 0;

bool wait_for_replacement(uint32_t generation, int timeout_ms) {
  std::unique_lock<std::mutex> lock(s_game_mutex);
  return s_game_changed.wait_for(
      lock, std::chrono::milliseconds(timeout_ms),
      [generation] { return s_game_generation != generation; });
}

template <typename Ready>
bool wait_for_condition(const Game &game, uint32_t generation, int timeout_ms,
                        Ready ready) {
  for (int waited = 0; waited < timeout_ms; waited += kPollIntervalMs) {
    if (ready())
      return true;
    if (!isProcessAlive(game.pid) ||
        wait_for_replacement(generation, kPollIntervalMs))
      return false;
  }
  return ready();
}

using game_agent::game_read;
using game_agent::game_write;
using game_agent::sprx_loaded;

struct ControlPageHeader {
  uint64_t magic;
  uint32_t layout_version;
  uint32_t page_size;
};

uint64_t find_control_page(pid_t pid) {
  return game_agent::find_page<ControlPageHeader>(
      pid, sizeof(ControlPage), [](const ControlPageHeader &header) {
        return header.magic == store::kControlMagic &&
               header.layout_version == store::kControlLayoutVersion &&
               header.page_size >= sizeof(ControlPage);
      });
}

uint32_t agent_build_checksum() {
  static const uint32_t checksum =
      game_agent::elf_checksum(kbm_agent_elf_start, kbm_agent_elf_size);
  return checksum;
}

time_t file_mtime(const std::string &path) {
  struct stat status {};
  return stat(path.c_str(), &status) == 0 ? status.st_mtime : 0;
}

std::string blocked_marker_path(const std::string &title_id) {
  return std::string(store::kStoreRoot) + "/blocked_" + title_id;
}

bool is_title_blocked(const std::string &title_id) {
  const std::string marker_path = blocked_marker_path(title_id);
  const time_t blocked_since = file_mtime(marker_path);
  if (!blocked_since)
    return false;
  const std::string title_profile_path =
      store::TitleProfilePath(store::kStoreRoot, title_id);
  if (file_mtime(title_profile_path) > blocked_since ||
      file_mtime(store::DefaultProfilePath(store::kStoreRoot)) >
          blocked_since) {
    (void)unlink(marker_path.c_str());
    return false;
  }
  return true;
}

bool is_supported_game(const std::string &title_id) {
  return aniketos::fps::is_ps5_native_title(title_id.c_str());
}

void clear_injected_state_locked() {
  s_injected_pid = -1;
  s_injected_title.clear();
  s_injected_at = 0;
}

uint64_t inject_agent(const Game &game, uint32_t generation,
                      bool replacing_agent) {
  const pid_t pid = game.pid;
  if (!wait_for_condition(game, generation, kPadLoadTimeoutMs, [pid] {
        return sprx_loaded(pid, "libScePad.sprx");
      })) {
    return 0;
  }
  if (wait_for_replacement(generation, kStartupSettleMs) ||
      !isProcessAlive(pid)) {
    return 0;
  }
  if (!replacing_agent && (sprx_loaded(pid, "libSceMouse.sprx") ||
                           sprx_loaded(pid, "libSceKeyboard.sprx"))) {
    return 0;
  }

  bool injected = false;
  {
    std::lock_guard<std::mutex> lock(inject_mutex());
    {
      std::lock_guard<std::mutex> game_lock(s_game_mutex);
      s_injected_pid = pid;
      s_injected_title = game.title_id;
      s_injected_at = time(nullptr);
    }
    injected = Inject_Toolbox(static_cast<int>(pid),
                              const_cast<uint8_t *>(kbm_agent_elf_start),
                              nullptr);
  }
  if (!injected) {
    if (isProcessAlive(pid)) {
      std::lock_guard<std::mutex> game_lock(s_game_mutex);
      clear_injected_state_locked();
    }
    return 0;
  }

  uint64_t page_address = 0;
  if (!wait_for_condition(
          game, generation, kAgentPageTimeoutMs,
          [pid, &page_address] {
            return (page_address = find_control_page(pid)) != 0;
          })) {
    return 0;
  }
  const uint32_t agent_build = agent_build_checksum();
  if (!game_write(pid, page_address + offsetof(ControlPage, agent_build),
                  &agent_build, sizeof(agent_build))) {
    return 0;
  }
  return page_address;
}

bool publish_profile(const Game &game, uint64_t page_address,
                     const store::Settings &settings) {
  store::Warnings warnings;
  const store::Profile profile =
      store::ResolveProfile(store::kStoreRoot, game.title_id, &warnings);
  auto blob = std::make_unique<store::ProfileBlob>();
  if (!store::Compile(profile, blob.get(), settings.suspend_key, &warnings))
    return false;
  if (!settings.enabled)
    blob->enabled = 0;

  const uint64_t generation_address =
      page_address + offsetof(ControlPage, profile_generation);
  uint32_t generation = 0;
  if (!game_read(game.pid, generation_address, &generation,
                 sizeof(generation))) {
    return false;
  }
  generation += (generation & 1u) ? 2u : 1u;
  if (!game_write(game.pid, generation_address, &generation,
                  sizeof(generation)) ||
      !game_write(game.pid, page_address + offsetof(ControlPage, profile),
                  blob.get(), sizeof(*blob))) {
    return false;
  }
  ++generation;
  if (!game_write(game.pid, generation_address, &generation,
                  sizeof(generation))) {
    return false;
  }
  return true;
}

void run_game_session(const Game &game, uint32_t generation) {
  const store::Settings settings = store::LoadSettings(store::kStoreRoot);
  uint64_t page_address = find_control_page(game.pid);
  const bool should_enable =
      settings.enabled && !if_exists(kKbmDisabledMarker) &&
      store::TitleEnabled(store::kStoreRoot, game.title_id) &&
      !is_title_blocked(game.title_id);
  if (!page_address) {
    if (!should_enable)
      return;
    page_address = inject_agent(game, generation, false);
    if (!page_address)
      return;
  } else if (should_enable) {
    uint32_t agent_build = 0;
    if (game_read(game.pid,
                  page_address + offsetof(ControlPage, agent_build),
                  &agent_build, sizeof(agent_build)) &&
        agent_build != agent_build_checksum()) {
      page_address = inject_agent(game, generation, true);
      if (!page_address)
        return;
    }
  }
  store::Settings effective_settings = settings;
  if (!should_enable)
    effective_settings.enabled = false;
  (void)publish_profile(game, page_address, effective_settings);
}

void *service_thread_main(void *) {
  std::unique_lock<std::mutex> lock(s_game_mutex);
  for (;;) {
    s_game_changed.wait(lock, [] { return s_session_pending; });
    s_session_pending = false;
    const Game game = s_current_game;
    const uint32_t generation = s_game_generation;
    lock.unlock();
    if (game.pid > 1)
      run_game_session(game, generation);
    lock.lock();
  }
  return nullptr;
}

void ensure_service_thread_locked() {
  static bool started = false;
  if (started)
    return;
  pthread_t thread{};
  started = pthread_create(&thread, nullptr, service_thread_main, nullptr) == 0;
  if (started)
    pthread_detach(thread);
}

void write_blocked_marker(const std::string &title_id) {
  const std::string path = blocked_marker_path(title_id);
  if (FILE *file = fopen(path.c_str(), "w"))
    fclose(file);
}

class LifecycleSubscriber final : public aniketos::lifecycle::ISubscriber {
public:
  int priority() const noexcept override { return 5; }

  bool on_event(const aniketos::lifecycle::Event &event) noexcept override {
    const aniketos::lifecycle::BigApp &app = event.app;
    std::lock_guard<std::mutex> lock(s_game_mutex);
    if (event.type == aniketos::lifecycle::EventType::BigAppExited) {
      if (app.pid == s_injected_pid) {
        const time_t elapsed = time(nullptr) - s_injected_at;
        if (elapsed >= 0 && elapsed < kCrashWindowSeconds)
          write_blocked_marker(s_injected_title);
        clear_injected_state_locked();
      }
      if (s_current_game.pid == app.pid) {
        s_current_game = Game{};
        ++s_game_generation;
        s_game_changed.notify_all();
      }
      return true;
    }
    ++s_game_generation;
    if (!is_supported_game(app.title_id)) {
      s_current_game = Game{};
      s_game_changed.notify_all();
      return true;
    }
    s_current_game = Game{app.pid, app.title_id};
    s_session_pending = true;
    ensure_service_thread_locked();
    s_game_changed.notify_all();
    return true;
  }
};

}

aniketos::lifecycle::ISubscriber &subscriber() {
  static LifecycleSubscriber value;
  return value;
}

void request_reload() {
  std::lock_guard<std::mutex> lock(s_game_mutex);
  if (s_current_game.pid <= 1)
    return;
  s_session_pending = true;
  ensure_service_thread_locked();
  s_game_changed.notify_all();
}

}
}
