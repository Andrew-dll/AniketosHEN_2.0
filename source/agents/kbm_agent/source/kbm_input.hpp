#pragma once

#include <stdarg.h>
#include <time.h>

#include "aniketos/kbm_engine.hpp"
#include "aniketos/kbm_types.hpp"

namespace aniketos::kbm::agent {

inline uint64_t NowUs() {
  timespec now;
  clock_gettime(CLOCK_MONOTONIC, &now);
  return static_cast<uint64_t>(now.tv_sec) * 1000000u +
         static_cast<uint64_t>(now.tv_nsec) / 1000u;
}

void LogInit();
void LogLine(const char *prefix, const char *fmt, va_list args);
bool InputInit();
bool InputStart(ControlPage *control);
bool TakeFrame(InputFrame *out);
void InputDiscard();
void InputStop();

}
