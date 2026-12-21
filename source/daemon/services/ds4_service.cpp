/* SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Ported from PoorDS4 (https://github.com/ItsBlurf/PoorDS4, by ItsBlurf,
 * GPL-3.0-or-later), which builds on Ghostcontrol by StonedModder.
 */

#include "ds4_service.hpp"

#include "game_agent_host.hpp"
#include "globalconf.hpp"
#include "kbm_service.hpp"

#include <aniketos/ds4_bridge.hpp>
#include <aniketos/fps_formula.hpp>
#include <aniketos/inject_stage.h>
#include <aniketos/notify.h>
#include <aniketos/proc_query.h>
#include <aniketos/settings.hpp>

#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <mutex>
#include <pthread.h>
#include <string>

extern "C" {
bool Inject_Toolbox(int pid, uint8_t *elf, aniketos_inject_stage *stage_out);
extern const uint8_t ds4_agent_elf_start[];
extern const int ds4_agent_elf_size;
}

namespace aniketos::daemon::ds4 {
namespace {

namespace bridge = ::aniketos::ds4;
using bridge::ControlPage;
using game_agent::game_read;
using game_agent::game_write;

constexpr int kPollIntervalMs = 250;
constexpr int kTogglePollIntervalMs = 1000;
constexpr int kPadLoadTimeoutMs = 90 * 1000;
constexpr int kStartupSettleMs = 5 * 1000;
constexpr int kAgentPageTimeoutMs = 10 * 1000;
constexpr int kRetireTimeoutMs = 3 * 1000;

struct Game {
  pid_t pid = -1;
};

std::mutex s_game_mutex;
std::condition_variable s_game_changed;
Game s_current_game;
uint32_t s_game_generation = 0;

bool wait_unless_replaced(uint32_t generation, int timeout_ms) {
  std::unique_lock<std::mutex> lock(s_game_mutex);
  return !s_game_changed.wait_for(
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
        !wait_unless_replaced(generation, kPollIntervalMs))
      return false;
  }
  return ready();
}

struct ControlPageHeader {
  uint64_t magic;
};

uint64_t find_control_page_at_hint(pid_t pid) {
  ControlPageHeader header{};
  if (!game_read(pid, bridge::kControlHint, &header, sizeof(header)) ||
      header.magic != bridge::kControlMagic)
    return 0;
  return bridge::kControlHint;
}

uint64_t find_control_page(pid_t pid) {
  if (const uint64_t page_address = find_control_page_at_hint(pid))
    return page_address;
  return game_agent::find_page<ControlPageHeader>(
      pid, bridge::kControlBytes, [](const ControlPageHeader &header) {
        return header.magic == bridge::kControlMagic;
      });
}

uint32_t agent_build_checksum() {
  static const uint32_t checksum =
      game_agent::elf_checksum(ds4_agent_elf_start, ds4_agent_elf_size);
  return checksum;
}

bool is_supported_game(const std::string &title_id) {
  return !title_id.empty() &&
         !aniketos::fps::is_ps4_bc_title(title_id.c_str()) &&
         title_id.compare(0, 4, "NPXS") != 0;
}

template <typename Field>
bool write_control_field(const Game &game, uint64_t page_address,
                         size_t offset, Field value) {
  return game_write(game.pid, page_address + offset, &value, sizeof(value));
}

uint64_t inject_agent(const Game &game, uint32_t generation) {
  const pid_t pid = game.pid;
  if (!wait_for_condition(game, generation, kPadLoadTimeoutMs, [pid] {
        return game_agent::sprx_loaded(pid, "libScePad.sprx");
      }))
    return 0;

  if (!wait_unless_replaced(generation, kStartupSettleMs) || !isProcessAlive(pid))
    return 0;

  bool injected = false;
  {
    std::lock_guard<std::mutex> lock(inject_mutex());
    injected = Inject_Toolbox(static_cast<int>(pid),
                              const_cast<uint8_t *>(ds4_agent_elf_start),
                              nullptr);
  }
  if (!injected)
    return 0;

  uint64_t page_address = 0;
  if (!wait_for_condition(
          game, generation, kAgentPageTimeoutMs,
          [pid, &page_address] {
            return (page_address = find_control_page(pid)) != 0;
          }))
    return 0;

  if (!write_control_field(game, page_address,
                           offsetof(ControlPage, agent_build),
                           agent_build_checksum()))
    return 0;

  return page_address;
}

bool retire_agent(const Game &game, uint32_t generation,
                  uint64_t page_address) {
  const pid_t pid = game.pid;
  return write_control_field(game, page_address,
                             offsetof(ControlPage, wanted),
                             static_cast<uint32_t>(bridge::kSwitchRetire)) &&
         wait_for_condition(game, generation, kRetireTimeoutMs,
                            [pid, page_address] {
                              uint64_t magic = 0;
                              return game_read(pid, page_address, &magic,
                                               sizeof(magic)) &&
                                     magic != bridge::kControlMagic;
                            });
}

void run_game_session(const Game &game, uint32_t generation) {
  uint64_t page_address = find_control_page_at_hint(game.pid);
  bool searched_for_existing_agent = false;
  bool gave_up_injection = false;
  int applied_switch = -1;
  bool notified_active = false;

  do {
    if (!isProcessAlive(game.pid))
      break;

    const bool wanted = g_settings.snapshot().ds4_in_ps5_games;
    if (page_address && wanted) {
      uint32_t agent_build = 0;
      if (game_read(game.pid,
                    page_address + offsetof(ControlPage, agent_build),
                    &agent_build, sizeof(agent_build)) &&
          agent_build != agent_build_checksum()) {
        if (!retire_agent(game, generation, page_address))
          break;
        page_address = 0;
        applied_switch = -1;
      }
    }

    if (!page_address && wanted && !searched_for_existing_agent) {
      searched_for_existing_agent = true;
      page_address = find_control_page(game.pid);
      continue;
    }

    if (!page_address && wanted && !gave_up_injection) {
      page_address = inject_agent(game, generation);
      gave_up_injection = !page_address;
    }

    if (page_address && applied_switch != static_cast<int>(wanted)) {
      if (!write_control_field(
              game, page_address, offsetof(ControlPage, wanted),
              static_cast<uint32_t>(wanted ? bridge::kSwitchOn
                                           : bridge::kSwitchOff)))
        break;
      applied_switch = wanted;
      notified_active = false;
    }

    if (page_address && wanted) {
      ControlPage control_page{};
      if (game_read(game.pid, page_address, &control_page,
                    sizeof(control_page)) &&
          control_page.magic == bridge::kControlMagic && !notified_active &&
          control_page.translated) {
        notified_active = true;
        aniketos_notify(true, "notify.ds4.active");
      }
    }
  } while (wait_unless_replaced(generation, kTogglePollIntervalMs));
}

void *service_thread_main(void *) {
  std::unique_lock<std::mutex> lock(s_game_mutex);
  for (;;) {
    s_game_changed.wait(lock, [] { return s_current_game.pid > 1; });
    const Game game = s_current_game;
    const uint32_t generation = s_game_generation;
    lock.unlock();
    run_game_session(game, generation);
    lock.lock();
    if (s_game_generation == generation)
      s_current_game = Game{};
  }
  return nullptr;
}

void ensure_service_thread_locked() {
  static bool started = false;
  if (started)
    return;
  pthread_t thread = nullptr;
  started = pthread_create(&thread, nullptr, service_thread_main, nullptr) == 0;
  if (started)
    pthread_detach(thread);
}

class LifecycleSubscriber final : public aniketos::lifecycle::ISubscriber {
public:
  int priority() const noexcept override { return 6; }

  bool on_event(const aniketos::lifecycle::Event &event) noexcept override {
    const aniketos::lifecycle::BigApp &app = event.app;
    std::lock_guard<std::mutex> lock(s_game_mutex);
    if (event.type == aniketos::lifecycle::EventType::BigAppExited) {
      if (s_current_game.pid == app.pid) {
        s_current_game = Game{};
        ++s_game_generation;
        s_game_changed.notify_all();
      }
      return true;
    }
    ++s_game_generation;
    s_current_game = is_supported_game(app.title_id) ? Game{app.pid} : Game{};
    if (s_current_game.pid > 1)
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

}
