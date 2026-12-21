#pragma once

#include <aniketos/kbm_types.hpp>

#include <cstdint>

namespace KbmCapture {

using aniketos::kbm::Input;

enum class State {
  None,
  Captured,
  Cancelled,
  TimedOut,
};

struct Result {
  State state;
  Input input;
  Input modifiers[aniketos::kbm::kMaxModifiers];
};

bool BeginCapture(uint32_t timeout_ms);
Result PollCapture();
void EndCapture();
void Tick();

}
