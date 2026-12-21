#include "aniketos_shell/input/pad_reader.hpp"

#include "aniketos_ui/monotonic_clock.hpp"
#include "hooked_funcs.hpp"
#include "x5guard/diag.hpp"

#include <algorithm>
#include <atomic>
#include <pthread.h>

extern "C" int scePadOpen(int user_id, int type, int index, const void *param);
extern "C" int scePadClose(int handle);
extern "C" int scePadReadState(int handle, void *data);

namespace AniketosShell::Input {
namespace {

using AniketosUI::MonotonicMs;
using AniketosUI::SleepMs;

struct ScePadTouch {
  uint16_t x;
  uint16_t y;
  uint8_t finger;
  uint8_t reserved[3];
};

struct ScePadTouchData {
  uint8_t fingers;
  uint8_t reserved0[3];
  uint32_t reserved1;
  ScePadTouch touch[2];
};

struct ScePadData {
  uint32_t buttons;
  struct {
    uint8_t x;
    uint8_t y;
  } left_stick;
  struct {
    uint8_t x;
    uint8_t y;
  } right_stick;
  struct {
    uint8_t l2;
    uint8_t r2;
  } analog_buttons;
  uint16_t reserved0;
  struct {
    float x;
    float y;
    float z;
    float w;
  } quat;
  struct {
    float x;
    float y;
    float z;
  } velocity;
  struct {
    float x;
    float y;
    float z;
  } acceleration;
  ScePadTouchData touch_data;
  uint8_t connected;
  uint8_t reserved1[3];
  uint64_t timestamp;
  uint8_t extension[16];
  uint8_t count;
  uint8_t reserved2[15];
};
static_assert(sizeof(ScePadData) == 120, "unexpected ScePadData ABI");

constexpr uint32_t kNativeSelect = 0x00000001u;
constexpr uint32_t kNativeL3 = 0x00000002u;
constexpr uint32_t kNativeR3 = 0x00000004u;
constexpr uint32_t kNativeOption = 0x00000008u;
constexpr uint32_t kNativeUp = 0x00000010u;
constexpr uint32_t kNativeRight = 0x00000020u;
constexpr uint32_t kNativeDown = 0x00000040u;
constexpr uint32_t kNativeLeft = 0x00000080u;
constexpr uint32_t kNativeL2 = 0x00000100u;
constexpr uint32_t kNativeR2 = 0x00000200u;
constexpr uint32_t kNativeL1 = 0x00000400u;
constexpr uint32_t kNativeR1 = 0x00000800u;
constexpr uint32_t kNativeTriangle = 0x00001000u;
constexpr uint32_t kNativeCircle = 0x00002000u;
constexpr uint32_t kNativeCross = 0x00004000u;
constexpr uint32_t kNativeSquare = 0x00008000u;
constexpr uint32_t kNativeTouchPad = 0x00100000u;
constexpr uint32_t kNativeIntercepted = 0x80000000u;

struct ButtonMapping {
  uint32_t native;
  GamePadButtons managed;
};

constexpr ButtonMapping kButtonMap[] = {
    {kNativeSelect, Select},
    {kNativeL3, L3},
    {kNativeR3, R3},
    {kNativeOption, Option},
    {kNativeLeft, Left},
    {kNativeUp, Up},
    {kNativeRight, Right},
    {kNativeDown, Down},
    {kNativeL2, L2},
    {kNativeR2, R2},
    {kNativeL1, L1},
    {kNativeR1, R1},
    {kNativeSquare, Square},
    {kNativeTriangle, Triangle},
    {kNativeCircle, Circle},
    {kNativeCross, Cross},
    {kNativeTouchPad, TouchPad},
};

constexpr uint32_t kCheatsCombo = kNativeL1 | kNativeL3 | kNativeR3;
constexpr uint32_t kNativeDirections =
    kNativeLeft | kNativeUp | kNativeRight | kNativeDown;
constexpr uint32_t kRepeatDirections[4] = {
    kNativeLeft,
    kNativeUp,
    kNativeRight,
    kNativeDown,
};
constexpr int kAxisCenter = 128;
constexpr int kAxisDeadZone = 20;
constexpr int kAxisSpan = 107;
constexpr int kStickDeadZone = 36;
constexpr uint64_t kToggleDebounceMs = 250;

std::atomic<bool> s_started{false};
std::atomic<bool> s_toggle_requested{false};
std::atomic<bool> s_cheats_toggle_requested{false};
std::atomic<bool> s_intercepted{false};
std::atomic<bool> s_capturing{false};
std::atomic<uint32_t> s_held{0};
std::atomic<bool> s_release_guard{false};
std::atomic<uint32_t> s_buttons_down{0};
std::atomic<uint32_t> s_buttons_repeated{0};
std::atomic<int> s_active_pad{-1};
std::atomic<int> s_left_stick_x{0};
std::atomic<int> s_left_stick_y{0};

struct RepeatState {
  uint64_t pressed_at = 0;
  uint64_t repeated_at = 0;
};

uint32_t to_managed_buttons(uint32_t native) {
  uint32_t managed = 0;
  for (const ButtonMapping &mapping : kButtonMap)
    if (native & mapping.native)
      managed |= static_cast<uint32_t>(mapping.managed);
  return managed;
}

void clear_left_stick() {
  s_left_stick_x.store(0, std::memory_order_release);
  s_left_stick_y.store(0, std::memory_order_release);
}

int normalize_axis(uint8_t raw) {
  const int centered = static_cast<int>(raw) - kAxisCenter;
  const int magnitude = centered < 0 ? -centered : centered;
  if (magnitude <= kAxisDeadZone)
    return 0;
  const int scaled =
      std::min(1000, (magnitude - kAxisDeadZone) * 1000 / kAxisSpan);
  return centered < 0 ? -scaled : scaled;
}

uint32_t stick_directions(const ScePadData &state) {
  const int x = static_cast<int>(state.left_stick.x) - kAxisCenter;
  const int y = static_cast<int>(state.left_stick.y) - kAxisCenter;
  const int ax = x < 0 ? -x : x;
  const int ay = y < 0 ? -y : y;
  if (ax < kStickDeadZone && ay < kStickDeadZone)
    return 0;
  if (ax >= ay)
    return x < 0 ? kNativeLeft : kNativeRight;
  return y < 0 ? kNativeUp : kNativeDown;
}

uint32_t repeated_directions(uint32_t held, uint32_t newly_down, uint64_t now,
                             RepeatState (&repeat)[4]) {
  uint32_t repeated = 0;
  for (int i = 0; i < 4; ++i) {
    RepeatState &item = repeat[i];
    const uint32_t direction = kRepeatDirections[i];
    if (!(held & direction)) {
      item = {};
      continue;
    }
    if (newly_down & direction) {
      item.pressed_at = now;
      item.repeated_at = now;
      continue;
    }
    const bool horizontal =
        direction == kNativeLeft || direction == kNativeRight;
    const uint64_t interval = horizontal ? 38u : kListRepeatMs;
    const uint64_t initial_delay = horizontal ? 260u : 340u;
    if (item.pressed_at && now - item.pressed_at >= initial_delay &&
        now - item.repeated_at >= interval) {
      repeated |= direction;
      item.repeated_at = now;
    }
  }
  return repeated;
}

void *reader_thread(void *) {
  int pad = -1;
  uint32_t previous_buttons = 0;
  uint32_t previous_directions = 0;
  bool touchpad_latched = false;
  bool cheats_latched = false;
  uint64_t last_toggle_ms = 0;
  RepeatState repeat[4]{};

  for (;;) {
    if (pad < 0) {
      int user_id = -1;
      if (sceUserServiceGetForegroundUser(&user_id) == 0 && user_id >= 0)
        pad = scePadOpen(user_id, 0, 0, nullptr);
      if (pad < 0) {
        SleepMs(500);
        continue;
      }
      previous_buttons = 0;
      previous_directions = 0;
      s_active_pad.store(pad, std::memory_order_release);
    }

    ScePadData state{};
    if (scePadReadState(pad, &state) != 0) {
      s_active_pad.store(-1, std::memory_order_release);
      (void)scePadClose(pad);
      pad = -1;
      previous_buttons = 0;
      previous_directions = 0;
      s_intercepted.store(false, std::memory_order_release);
      s_held.store(0, std::memory_order_release);
      s_release_guard.store(false, std::memory_order_release);
      s_buttons_down.store(0, std::memory_order_release);
      s_buttons_repeated.store(0, std::memory_order_release);
      touchpad_latched = false;
      cheats_latched = false;
      clear_left_stick();
      for (RepeatState &item : repeat)
        item = {};
      SleepMs(100);
      continue;
    }

    const bool intercepted = (state.buttons & kNativeIntercepted) != 0;
    (void)s_intercepted.exchange(intercepted, std::memory_order_acq_rel);
    const uint32_t native_down = state.buttons & ~previous_buttons;
    const uint32_t directions =
        (state.buttons & kNativeDirections) | stick_directions(state);
    const bool touchpad_down = (state.buttons & kNativeTouchPad) != 0;
    const bool cheats_down = (state.buttons & kCheatsCombo) == kCheatsCombo;
    if (touchpad_down && !touchpad_latched) {
      touchpad_latched = true;
      const uint64_t now = MonotonicMs();
      if (now - last_toggle_ms >= kToggleDebounceMs) {
        last_toggle_ms = now;
        s_toggle_requested.store(true, std::memory_order_release);
      }
    } else if (!touchpad_down) {
      touchpad_latched = false;
    }
    if (cheats_down && !cheats_latched) {
      cheats_latched = true;
      s_cheats_toggle_requested.store(true, std::memory_order_release);
    } else if (!cheats_down) {
      cheats_latched = false;
    }

    if (s_capturing.load(std::memory_order_acquire) && !touchpad_down) {
      const uint32_t directions_down = directions & ~previous_directions;
      const uint32_t repeated_bits =
          repeated_directions(directions, directions_down, MonotonicMs(),
                              repeat);
      const uint32_t repeated_managed = to_managed_buttons(repeated_bits);
      const uint32_t managed_down =
          to_managed_buttons(native_down & ~kNativeDirections) |
          to_managed_buttons(directions_down) | repeated_managed;
      if (managed_down)
        s_buttons_down.fetch_or(managed_down, std::memory_order_acq_rel);
      if (repeated_managed)
        s_buttons_repeated.fetch_or(repeated_managed,
                                    std::memory_order_acq_rel);

      s_left_stick_x.store(normalize_axis(state.left_stick.x),
                           std::memory_order_release);
      s_left_stick_y.store(normalize_axis(state.left_stick.y),
                           std::memory_order_release);
    } else {
      clear_left_stick();
      for (RepeatState &item : repeat)
        item = {};
    }
    s_held.store(state.buttons, std::memory_order_release);
    if (!state.buttons)
      s_release_guard.store(false, std::memory_order_release);
    previous_buttons = state.buttons;
    previous_directions = directions;
    SleepMs(IsMenuCapturing() ? 8 : 16);
  }
}

}

bool Start() {
  bool expected = false;
  if (!s_started.compare_exchange_strong(expected, true))
    return true;
  pthread_t thread{};
  if (pthread_create(&thread, nullptr, reader_thread, nullptr) != 0) {
    s_started.store(false);
    X5Guard::Diag::FeatureOff("PadReader", "pad reader thread not created");
    return false;
  }
  pthread_detach(thread);
  return true;
}

bool ConsumeToggleRequest() {
  return s_toggle_requested.exchange(false, std::memory_order_acq_rel);
}

bool ConsumeCheatsToggleRequest() {
  return s_cheats_toggle_requested.exchange(false, std::memory_order_acq_rel);
}

bool IsIntercepted() { return s_intercepted.load(std::memory_order_acquire); }

uint32_t HeldButtons() {
  return s_held.load(std::memory_order_acquire) & ~kNativeIntercepted;
}

uint32_t ConsumeRepeatedButtons() {
  return s_buttons_repeated.exchange(0, std::memory_order_acq_rel);
}

uint32_t ConsumeButtonsDown() {
  return s_buttons_down.exchange(0, std::memory_order_acq_rel);
}

void ReadLeftStick(float &x, float &y) {
  x = s_left_stick_x.load(std::memory_order_acquire) / 1000.0f;
  y = s_left_stick_y.load(std::memory_order_acquire) / 1000.0f;
}

void SetMenuCapturing(bool capturing) {
  const bool was = s_capturing.exchange(capturing, std::memory_order_acq_rel);
  if (capturing)
    return;
  if (was && s_held.load(std::memory_order_acquire) != 0)
    s_release_guard.store(true, std::memory_order_release);
  s_buttons_down.store(0, std::memory_order_release);
  s_buttons_repeated.store(0, std::memory_order_release);
  clear_left_stick();
}

bool IsMenuCapturing() {
  return s_capturing.load(std::memory_order_acquire) ||
         s_release_guard.load(std::memory_order_acquire);
}

int ActivePadHandle() { return s_active_pad.load(std::memory_order_acquire); }

}
