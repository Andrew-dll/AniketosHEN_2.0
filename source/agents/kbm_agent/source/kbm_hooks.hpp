#pragma once

#include <stdint.h>

#include "aniketos/kbm_types.hpp"

namespace aniketos::kbm::hooks {

enum Kind : uint32_t {
  kReadState = 0,
  kRead = 1,
  kReadStateExt = 2,
  kReadExt = 3,
  kKindCount = 4,
};

using TickFn = void (*)(const ProfileBlob *profile, bool profile_changed,
                        PadState *out);
using LogFn = void (*)(const char *fmt, ...);

bool Init(TickFn tick, LogFn log);
void Service();
bool Superseded();
bool ProfileEnabled();
void Unhook();
ControlPage *Control();
int FindImportSlots(const void *fn, uint64_t **out, int max);
void SwapSlot(uint64_t *slot, uint64_t from, uint64_t to);

}
