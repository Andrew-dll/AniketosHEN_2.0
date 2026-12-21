#include <stdarg.h>
#include <unistd.h>

#include "kbm_hooks.hpp"
#include "kbm_input.hpp"

#include <aniketos/kbm_engine.hpp>

using namespace aniketos::kbm;

namespace {

Engine s_engine;

__attribute__((format(printf, 1, 2))) void Log(const char *fmt, ...) {
  va_list args;
  va_start(args, fmt);
  agent::LogLine("[KBM-AGENT] ", fmt, args);
  va_end(args);
}

void Tick(const ProfileBlob *profile, bool profile_changed, PadState *out) {
  InputFrame frame;
  if (profile_changed) {
    s_engine.SetProfile(profile);
    (void)agent::TakeFrame(&frame);
  }
  agent::TakeFrame(&frame);
  s_engine.Tick(frame, out);
}

[[noreturn]] void Park() {
  for (;;)
    sleep(3600);
}

}

int main() {
  agent::LogInit();
  Log("agent in pid %d", getpid());

  if (!agent::InputInit()) {
    Log("no mouse or keyboard API; the game is left alone");
    Park();
  }

  int tries = 0;
  while (!hooks::Init(Tick, Log)) {
    if (++tries >= 30) {
      Log("hooks not installed after %d tries; the game is left alone", tries);
      Park();
    }
    sleep(1);
  }

  ControlPage *control = hooks::Control();
  if (!agent::InputStart(control)) {
    hooks::Unhook();
    Park();
  }
  __atomic_or_fetch(&control->agent_status, kStatusRunning, __ATOMIC_RELEASE);

  while (!hooks::Superseded()) {
    hooks::Service();
    usleep(200000);
  }
  Log("replaced by a newer agent; stopping");
  agent::InputStop();
  Park();
}
