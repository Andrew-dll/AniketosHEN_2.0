#include "kbm_input.hpp"

#include <atomic>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include <ps5/kernel.h>

#include "kbm_hooks.hpp"

namespace aniketos::kbm::agent {
namespace {

uint32_t s_kernel_handle;
int (*s_log_out)(int, const char *);
uint64_t s_log_window_us;
int s_log_count;
int s_log_dropped;
constexpr int kLogsPerSecond = 8;

__attribute__((format(printf, 1, 2))) void LogInput(const char *fmt, ...) {
  if (!s_log_out)
    return;
  const uint64_t now = NowUs();
  if (now - s_log_window_us >= 1000000) {
    if (s_log_dropped) {
      char line[64];
      snprintf(line, sizeof(line), "[KBM-INPUT] (%d lines dropped)\n",
               s_log_dropped);
      s_log_out(0, line);
    }
    s_log_window_us = now;
    s_log_count = 0;
    s_log_dropped = 0;
  }
  if (++s_log_count > kLogsPerSecond) {
    ++s_log_dropped;
    return;
  }
  va_list args;
  va_start(args, fmt);
  LogLine("[KBM-INPUT] ", fmt, args);
  va_end(args);
}

const char *(*s_sandbox_word)();
int (*s_load_start_module)(const char *, size_t, const void *, uint32_t, void *,
                           int *);
int (*s_set_thread_priority)(pthread_t, int);

template <typename Fn>
void BindSymbol(Fn &target, uint32_t module, const char *name) {
  const intptr_t address =
      module ? kernel_dynlib_dlsym(getpid(), module, name) : 0;
  if (address <= 0)
    LogInput("%s not found", name);
  target = address > 0 ? reinterpret_cast<Fn>(address) : nullptr;
}

uint32_t ResolveModule(const char *name) {
  uint32_t handle = 0;
  if (kernel_dynlib_handle(getpid(), name, &handle) == 0)
    return handle;
  const char *word = s_sandbox_word ? s_sandbox_word() : nullptr;
  constexpr const char *kDirectories[] = {"common/lib", "common_ex/lib"};
  char path[256];
  int load_status = 0;
  for (int i = 0; i < 4 && s_load_start_module; ++i) {
    if (i < 2 && !word)
      continue;
    const bool extended = (i & 1) != 0;
    if (i < 2) {
      snprintf(path, sizeof(path), "/%s%s/%s/%s", word,
               extended ? "_ex" : "", kDirectories[i], name);
    } else {
      snprintf(path, sizeof(path), "/%s/%s/%s",
               extended ? "system_ex" : "system", kDirectories[i - 2], name);
    }
    int start_error = 0;
    load_status =
        s_load_start_module(path, 0, nullptr, 0, nullptr, &start_error);
    if (kernel_dynlib_handle(getpid(), name, &handle) == 0) {
      LogInput("%s loaded from %s", name, path);
      return handle;
    }
  }
  LogInput("%s not loaded (0x%x, word %s)", name,
           static_cast<unsigned>(load_status), word ? word : "?");
  return 0;
}

struct MouseData {
  uint64_t timestamp;
  uint8_t connected;
  uint8_t padding[3];
  uint32_t buttons;
  int32_t x;
  int32_t y;
  int32_t wheel;
  int32_t tilt;
  uint8_t reserved[8];
};
static_assert(sizeof(MouseData) == 40, "SceMouseData");

struct MouseOpenParam {
  uint8_t behavior;
  uint8_t reserved[7];
};
constexpr uint8_t kMouseMerged = 0x01;
constexpr uint32_t kMouseIntercepted = 0x80000000u;

struct ImeKeycode {
  uint16_t keycode;
  uint16_t character;
  uint32_t status;
  uint32_t type;
  int32_t user;
  uint32_t resource;
  uint64_t timestamp;
};

struct ImeEvent {
  uint32_t id;
  uint32_t pad;
  union {
    ImeKeycode keycode;
    uint8_t raw[64];
  } param;
};

using ImeHandler = void (*)(void *arg, const ImeEvent *event);

struct ImeKeyboardParam {
  uint32_t option;
  int8_t reserved1[4];
  void *arg;
  ImeHandler handler;
  int8_t reserved2[8];
};
constexpr uint32_t kImeKeyDown = 0x101;
constexpr uint32_t kImeKeyUp = 0x102;
constexpr uint32_t kImeKeyRepeat = 0x103;
constexpr uint32_t kImeConnection = 0x104;
constexpr uint32_t kImeDisconnection = 0x105;
constexpr uint32_t kImeAbort = 0x106;
constexpr int kImeBusy = static_cast<int>(0x80bc0001u);
constexpr int kImeNotOpen = static_cast<int>(0x80bc0002u);
constexpr Input kModifierFirst = 0xe0;

struct Api {
  int (*foreground_user)(int *) = nullptr;
  int (*mouse_init)() = nullptr;
  int (*mouse_open)(int, int, int, const MouseOpenParam *) = nullptr;
  int (*mouse_read)(int, MouseData *, int) = nullptr;
  int (*mouse_close)(int) = nullptr;
  int (*ime_open)(int, const ImeKeyboardParam *) = nullptr;
  int (*ime_update)(ImeHandler) = nullptr;
  int (*ime_close)(int) = nullptr;
};
Api s_api;

bool IsMouseUsable() {
  return s_api.mouse_open && s_api.mouse_read && s_api.mouse_close;
}

bool IsKeyboardUsable() {
  return s_api.ime_open && s_api.ime_update && s_api.ime_close;
}

constexpr int kWords = (kInputCount + 63) / 64;
constexpr int kMouseButtonWord = kMouseButtonFirst / 64;
constexpr int kKeyWords = kMouseButtonWord;
static_assert(sizeof(InputFrame::down) <= kWords * 8, "held set");
static_assert(kMouseButtonFirst == kKeyWords * 64 &&
                  kMouseButtonLast < (kMouseButtonWord + 1) * 64,
              "mouse buttons are the low byte of their word");
static_assert(kKeyWords < kWords, "mouse button word fits");

std::atomic<uint64_t> s_held[kWords];
std::atomic<uint64_t> s_pressed[kWords];
std::atomic<int32_t> s_dx;
std::atomic<int32_t> s_dy;
std::atomic<int32_t> s_wheel;
std::atomic<int32_t> s_tilt;
std::atomic<uint64_t> s_alive_us;
std::atomic<uint64_t> s_last_take_us;
std::atomic<bool> s_running;
std::atomic<bool> s_stop;
constexpr uint64_t kStaleUs = 500000;
constexpr uint64_t kTakeGapUs = 100000;

void DiscardPending() {
  for (auto &word : s_pressed)
    word.store(0, std::memory_order_relaxed);
  s_dx.store(0, std::memory_order_relaxed);
  s_dy.store(0, std::memory_order_relaxed);
  s_wheel.store(0, std::memory_order_relaxed);
  s_tilt.store(0, std::memory_order_relaxed);
}

constexpr int kImeRingSize = 64;
ImeEvent s_ime_ring[kImeRingSize];
std::atomic<uint32_t> s_ime_ring_head;
std::atomic<uint32_t> s_ime_ring_tail;
std::atomic<bool> s_keyboard_owned;
std::atomic<bool> s_game_pumps_ime;
std::atomic<void *> s_game_ime_arg;
constexpr int kMaxImeSlots = 8;
uint64_t *s_ime_slots[kMaxImeSlots];
uint64_t s_ime_hook_addrs[kMaxImeSlots];
uint64_t s_ime_originals[kMaxImeSlots];
int s_ime_slot_count;

void ForwardImeEvent(const ImeEvent &event) {
  if (!s_game_pumps_ime.load(std::memory_order_relaxed))
    return;
  const uint32_t head = s_ime_ring_head.load(std::memory_order_relaxed);
  if (head - s_ime_ring_tail.load(std::memory_order_acquire) >= kImeRingSize)
    return;
  s_ime_ring[head & (kImeRingSize - 1)] = event;
  s_ime_ring_head.store(head + 1, std::memory_order_release);
}

int GameImeUpdate(ImeHandler handler) {
  s_game_pumps_ime.store(true, std::memory_order_relaxed);
  if (!s_keyboard_owned.load(std::memory_order_acquire))
    return s_api.ime_update(handler);
  void *const arg = s_game_ime_arg.load(std::memory_order_relaxed);
  uint32_t tail = s_ime_ring_tail.load(std::memory_order_relaxed);
  const uint32_t head = s_ime_ring_head.load(std::memory_order_acquire);
  for (; tail != head; ++tail) {
    const ImeEvent event = s_ime_ring[tail & (kImeRingSize - 1)];
    s_ime_ring_tail.store(tail + 1, std::memory_order_release);
    if (handler)
      handler(arg, &event);
  }
  return 0;
}

int GameKeyboardOpen(int user, const ImeKeyboardParam *param) {
  if (param)
    s_game_ime_arg.store(param->arg, std::memory_order_relaxed);
  if (s_keyboard_owned.load(std::memory_order_acquire))
    return 0;
  return s_api.ime_open(user, param);
}

void PatchImportSlots(const void *real, const void *replacement) {
  uint64_t *found[kMaxImeSlots];
  const int count =
      hooks::FindImportSlots(real, found, kMaxImeSlots - s_ime_slot_count);
  for (int i = 0; i < count && s_ime_slot_count < kMaxImeSlots; ++i) {
    uint64_t expected = reinterpret_cast<uint64_t>(real);
    if (!__atomic_compare_exchange_n(
            found[i], &expected, reinterpret_cast<uint64_t>(replacement),
            false, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED))
      continue;
    s_ime_slots[s_ime_slot_count] = found[i];
    s_ime_hook_addrs[s_ime_slot_count] =
        reinterpret_cast<uint64_t>(replacement);
    s_ime_originals[s_ime_slot_count++] = reinterpret_cast<uint64_t>(real);
  }
}

void HookGameIme() {
  PatchImportSlots(reinterpret_cast<const void *>(s_api.ime_update),
                   reinterpret_cast<const void *>(&GameImeUpdate));
  PatchImportSlots(reinterpret_cast<const void *>(s_api.ime_open),
                   reinterpret_cast<const void *>(&GameKeyboardOpen));
  LogInput("game IME import slots forwarded: %d", s_ime_slot_count);
}

void UnhookGameIme() {
  for (int i = 0; i < s_ime_slot_count; ++i) {
    hooks::SwapSlot(s_ime_slots[i], s_ime_hook_addrs[i],
                    s_ime_originals[i]);
  }
  s_ime_slot_count = 0;
}

pthread_t s_reader_thread;
ControlPage *s_control;
int s_user = -1;
int s_mouse_handle = -1;
int s_mouse_error;
bool s_mouse_connected;
uint8_t s_mouse_buttons;
uint64_t s_mouse_retry_us;
uint64_t s_mouse_seen_us;
int s_ime_user = -1;
int s_ime_error;
bool s_keyboard_lost;
bool s_keyboard_connected;
bool s_game_keyboard_closed;
int s_ime_busy_count;
uint64_t s_ime_retry_us;
uint64_t s_keys[kKeyWords];
int s_sample_count;
int s_key_press_count;
constexpr uint64_t kRetryUs = 1000000;
constexpr uint64_t kBusyRetryUs = 5000000;
constexpr uint64_t kMouseGoneUs = 200000;
constexpr int kReaderPriority = 767;

void SetStatus(uint32_t bit, bool on) {
  if (!s_control)
    return;
  if (on)
    __atomic_fetch_or(&s_control->agent_status, bit, __ATOMIC_RELAXED);
  else
    __atomic_fetch_and(&s_control->agent_status, ~bit, __ATOMIC_RELAXED);
}

void PublishHeld() {
  for (int word = 0; word < kKeyWords; ++word)
    s_held[word].store(s_keys[word], std::memory_order_relaxed);
  s_held[kMouseButtonWord].store(s_mouse_buttons, std::memory_order_relaxed);
}

void SetKey(Input key, bool down) {
  const int word = key >> 6;
  const uint64_t bit = 1ull << (key & 63);
  if (!down) {
    s_keys[word] &= ~bit;
    return;
  }
  if ((s_keys[word] & bit) == 0) {
    s_keys[word] |= bit;
    s_pressed[word].fetch_or(bit, std::memory_order_relaxed);
  }
}

void OnImeEvent(void *, const ImeEvent *event) {
  if (!event)
    return;
  const uint16_t key = event->param.keycode.keycode;
  switch (event->id) {
  case kImeKeyDown:
  case kImeKeyUp:
  case kImeKeyRepeat: {
    s_keyboard_connected = true;
    const uint32_t mods = (event->param.keycode.status >> 8) & 0xff;
    for (int bit = 0; bit < 8; ++bit) {
      SetKey(static_cast<Input>(kModifierFirst + bit),
             (mods & (1u << bit)) != 0);
    }
    if (event->id != kImeKeyRepeat && key >= kKeyFirst && key <= kKeyLast) {
      SetKey(key, event->id == kImeKeyDown);
      if (event->id == kImeKeyDown)
        ++s_key_press_count;
    }
    break;
  }
  case kImeConnection:
  case kImeDisconnection:
  case kImeAbort:
    memset(s_keys, 0, sizeof(s_keys));
    s_keyboard_connected = event->id == kImeConnection;
    LogInput("keyboard %s", event->id == kImeConnection
                                ? "connected"
                            : event->id == kImeDisconnection
                                ? "disconnected"
                                : "taken away (abort)");
    if (event->id == kImeAbort)
      s_keyboard_lost = true;
    break;
  default:
    break;
  }
  ForwardImeEvent(*event);
}

void CloseMouse() {
  if (s_mouse_handle >= 0) {
    s_api.mouse_close(s_mouse_handle);
    LogInput("mouse closed");
  }
  s_mouse_handle = -1;
  s_mouse_buttons = 0;
  s_mouse_connected = false;
  SetStatus(kStatusMouseOpen, false);
}

void OpenMouse(uint64_t now) {
  s_mouse_retry_us = now + kRetryUs;
  const MouseOpenParam param{kMouseMerged, {}};
  const int handle = s_api.mouse_open(s_user, 0, 0, &param);
  if (handle < 0) {
    if (handle != s_mouse_error) {
      LogInput("mouse open for user 0x%x failed: 0x%x",
               static_cast<unsigned>(s_user), static_cast<unsigned>(handle));
    }
    s_mouse_error = handle;
    return;
  }
  s_mouse_handle = handle;
  s_mouse_error = 0;
  s_mouse_connected = false;
  s_mouse_seen_us = now;
  SetStatus(kStatusMouseOpen, true);
  LogInput("mouse open for user 0x%x (handle %d)", static_cast<unsigned>(s_user),
           handle);
}

void ReadMouse(uint64_t now) {
  MouseData samples[64];
  const int count = s_api.mouse_read(s_mouse_handle, samples, 64);
  if (count < 0) {
    LogInput("mouse read failed: 0x%x", static_cast<unsigned>(count));
    CloseMouse();
    s_mouse_retry_us = now + kRetryUs;
    return;
  }
  int32_t dx = 0;
  int32_t dy = 0;
  int32_t wheel = 0;
  int32_t tilt = 0;
  uint8_t buttons = s_mouse_buttons;
  uint8_t pressed_buttons = 0;
  bool connected = false;
  for (int i = 0; i < count; ++i) {
    const MouseData &sample = samples[i];
    if (!sample.connected)
      continue;
    connected = true;
    if (sample.buttons & kMouseIntercepted) {
      buttons = 0;
      continue;
    }
    dx += sample.x;
    dy += sample.y;
    wheel += sample.wheel;
    tilt += sample.tilt;
    const uint8_t down = static_cast<uint8_t>(sample.buttons);
    pressed_buttons |= down & static_cast<uint8_t>(~buttons);
    buttons = down;
    ++s_sample_count;
  }
  if (connected)
    s_mouse_seen_us = now;
  if (count > 0 && connected != s_mouse_connected) {
    LogInput("mouse %s", connected ? "connected" : "unplugged");
    s_mouse_connected = connected;
  }
  if ((count > 0 && !connected) || now - s_mouse_seen_us > kMouseGoneUs)
    buttons = 0;
  s_mouse_buttons = buttons;
  if (pressed_buttons) {
    s_pressed[kMouseButtonWord].fetch_or(pressed_buttons,
                                         std::memory_order_relaxed);
  }
  if (dx)
    s_dx.fetch_add(dx, std::memory_order_relaxed);
  if (dy)
    s_dy.fetch_add(dy, std::memory_order_relaxed);
  if (wheel)
    s_wheel.fetch_add(wheel, std::memory_order_relaxed);
  if (tilt)
    s_tilt.fetch_add(tilt, std::memory_order_relaxed);
}

void DisownKeyboard() {
  s_keyboard_owned.store(false, std::memory_order_release);
  s_ime_user = -1;
  s_keyboard_connected = false;
  SetStatus(kStatusKeyboardOpen, false);
}

void CloseKeyboard() {
  if (s_ime_user >= 0 && !s_keyboard_lost) {
    LogInput("keyboard close -> 0x%x",
             static_cast<unsigned>(s_api.ime_close(s_ime_user)));
  }
  DisownKeyboard();
  memset(s_keys, 0, sizeof(s_keys));
}

void OpenKeyboard(uint64_t now) {
  s_ime_retry_us = now + kRetryUs;
  ImeKeyboardParam param{};
  param.handler = OnImeEvent;
  int result = s_api.ime_open(s_user, &param);
  if (result == kImeBusy && !s_game_keyboard_closed) {
    s_game_keyboard_closed = true;
    const int close_result = s_api.ime_close(s_user);
    result = s_api.ime_open(s_user, &param);
    LogInput("keyboard held by the game: close 0x%x, open again 0x%x",
             static_cast<unsigned>(close_result),
             static_cast<unsigned>(result));
  }
  if (result == kImeBusy) {
    if (++s_ime_busy_count == 1) {
      s_ime_retry_us = now + kBusyRetryUs;
    } else {
      s_ime_retry_us = UINT64_MAX;
      LogInput("keyboard stays busy: giving up on it");
    }
    return;
  }
  if (result != 0) {
    if (result != s_ime_error) {
      LogInput("keyboard open for user 0x%x failed: 0x%x",
               static_cast<unsigned>(s_user), static_cast<unsigned>(result));
    }
    s_ime_error = result;
    return;
  }
  s_ime_user = s_user;
  s_ime_error = 0;
  s_ime_busy_count = 0;
  s_keyboard_lost = false;
  s_keyboard_owned.store(true, std::memory_order_release);
  SetStatus(kStatusKeyboardOpen, true);
  LogInput("keyboard open for user 0x%x", static_cast<unsigned>(s_user));
}

void PumpKeyboard(uint64_t now) {
  const int result = s_api.ime_update(OnImeEvent);
  if (result == kImeNotOpen) {
    s_keyboard_lost = true;
  } else if (result != 0 && result != s_ime_error) {
    LogInput("keyboard update: 0x%x", static_cast<unsigned>(result));
    s_ime_error = result;
  }
  if (s_keyboard_lost) {
    LogInput("keyboard lost (0x%x)", static_cast<unsigned>(result));
    DisownKeyboard();
    memset(s_keys, 0, sizeof(s_keys));
    s_ime_retry_us = now + kRetryUs;
  }
}

void FollowUser() {
  int user = -1;
  if (!s_api.foreground_user || s_api.foreground_user(&user) != 0 || user < 0 ||
      user == s_user)
    return;
  if (s_user >= 0) {
    LogInput("foreground user 0x%x -> 0x%x", static_cast<unsigned>(s_user),
             static_cast<unsigned>(user));
  }
  if (s_mouse_handle >= 0)
    CloseMouse();
  if (s_ime_user >= 0)
    CloseKeyboard();
  s_mouse_buttons = 0;
  memset(s_keys, 0, sizeof(s_keys));
  DiscardPending();
  PublishHeld();
  s_user = user;
  s_mouse_retry_us = 0;
  s_ime_retry_us = 0;
  s_mouse_error = 0;
  s_ime_error = 0;
  s_ime_busy_count = 0;
  s_game_keyboard_closed = false;
}

void WaitForOlderAgent() {
  if (!s_control)
    return;
  const uint64_t deadline_us = NowUs() + 500000;
  while (__atomic_load_n(&s_control->agent_status, __ATOMIC_ACQUIRE) &
         (kStatusMouseOpen | kStatusKeyboardOpen)) {
    if (NowUs() >= deadline_us) {
      LogInput("the agent before still holds input; going ahead");
      SetStatus(kStatusMouseOpen | kStatusKeyboardOpen, false);
      break;
    }
    s_alive_us.store(NowUs(), std::memory_order_release);
    usleep(10000);
  }
}

void *Reader(void *) {
  if (s_set_thread_priority)
    s_set_thread_priority(pthread_self(), kReaderPriority);
  WaitForOlderAgent();
  if (IsKeyboardUsable())
    HookGameIme();
  uint64_t next_user_check_us = 0;
  uint64_t next_stats_us = NowUs();
  while (!s_stop.load(std::memory_order_acquire)) {
    const uint64_t now = NowUs();
    if (now >= next_user_check_us) {
      next_user_check_us = now + kRetryUs;
      FollowUser();
    }
    if (s_user >= 0 && s_mouse_handle < 0 && IsMouseUsable() &&
        now >= s_mouse_retry_us) {
      OpenMouse(now);
    }
    if (s_user >= 0 && s_ime_user < 0 && IsKeyboardUsable() &&
        now >= s_ime_retry_us) {
      OpenKeyboard(now);
    }
    if (s_mouse_handle >= 0)
      ReadMouse(now);
    if (s_ime_user >= 0)
      PumpKeyboard(now);
    PublishHeld();
    s_alive_us.store(NowUs(), std::memory_order_release);
    if (s_control)
      __atomic_fetch_add(&s_control->heartbeat, 1u, __ATOMIC_RELAXED);
    if (now - next_stats_us >= 60000000) {
      if (s_sample_count || s_key_press_count) {
        LogInput("60 s: mouse samples %d, key presses %d (user 0x%x, mouse %d, "
                 "keyboard %s)",
                 s_sample_count, s_key_press_count,
                 static_cast<unsigned>(s_user), s_mouse_handle,
                 s_ime_user >= 0 ? "open" : "closed");
      }
      s_sample_count = 0;
      s_key_press_count = 0;
      next_stats_us = now;
    }
    const bool device_connected = s_mouse_connected || s_keyboard_connected;
    const bool fast_poll = device_connected && hooks::ProfileEnabled();
    const bool ime_poll = s_keyboard_connected && s_ime_user >= 0;
    usleep(fast_poll ? 4000 : ime_poll ? 16000 : 50000);
  }
  UnhookGameIme();
  if (s_mouse_handle >= 0)
    CloseMouse();
  if (s_ime_user >= 0)
    CloseKeyboard();
  PublishHeld();
  return nullptr;
}

int16_t ClampToInt16(int32_t value) {
  if (value > 32767)
    return 32767;
  if (value < -32767)
    return -32767;
  return static_cast<int16_t>(value);
}

}

void LogInit() {
  if (kernel_dynlib_handle(getpid(), "libkernel.sprx", &s_kernel_handle) != 0)
    kernel_dynlib_handle(getpid(), "libkernel_sys.sprx", &s_kernel_handle);
  BindSymbol(s_log_out, s_kernel_handle, "sceKernelDebugOutText");
}

void LogLine(const char *prefix, const char *fmt, va_list args) {
  if (!s_log_out)
    return;
  char line[256];
  int length = snprintf(line, sizeof(line) - 1, "%s", prefix);
  if (length < 0)
    length = 0;
  if (length > static_cast<int>(sizeof(line)) - 2)
    length = static_cast<int>(sizeof(line)) - 2;
  const int written =
      vsnprintf(line + length, sizeof(line) - length - 1, fmt, args);
  if (written > 0) {
    const int max_written = static_cast<int>(sizeof(line)) - 2 - length;
    length += written < max_written ? written : max_written;
  }
  line[length] = '\n';
  line[length + 1] = '\0';
  s_log_out(0, line);
}

bool InputInit() {
  BindSymbol(s_sandbox_word, s_kernel_handle,
             "sceKernelGetFsSandboxRandomWord");
  BindSymbol(s_load_start_module, s_kernel_handle, "sceKernelLoadStartModule");
  BindSymbol(s_set_thread_priority, s_kernel_handle, "scePthreadSetprio");

  const uint32_t user_service = ResolveModule("libSceUserService.sprx");
  BindSymbol(s_api.foreground_user, user_service,
             "sceUserServiceGetForegroundUser");
  const uint32_t mouse_module = ResolveModule("libSceMouse.sprx");
  BindSymbol(s_api.mouse_init, mouse_module, "sceMouseInit");
  BindSymbol(s_api.mouse_open, mouse_module, "sceMouseOpen");
  BindSymbol(s_api.mouse_read, mouse_module, "sceMouseRead");
  BindSymbol(s_api.mouse_close, mouse_module, "sceMouseClose");
  const uint32_t ime_module = ResolveModule("libSceIme.sprx");
  BindSymbol(s_api.ime_open, ime_module, "sceImeKeyboardOpen");
  BindSymbol(s_api.ime_update, ime_module, "sceImeUpdate");
  BindSymbol(s_api.ime_close, ime_module, "sceImeKeyboardClose");

  if (IsMouseUsable() && s_api.mouse_init) {
    LogInput("mouse init 0x%x",
             static_cast<unsigned>(s_api.mouse_init()));
  }
  if (!s_api.foreground_user || (!IsMouseUsable() && !IsKeyboardUsable())) {
    LogInput("no input: user %d, mouse %d, keyboard %d",
             s_api.foreground_user != nullptr, IsMouseUsable(),
             IsKeyboardUsable());
    return false;
  }
  return true;
}

bool InputStart(ControlPage *control) {
  if (s_running.load(std::memory_order_acquire))
    return true;
  s_control = control;
  s_stop.store(false, std::memory_order_release);
  s_alive_us.store(NowUs(), std::memory_order_release);
  if (pthread_create(&s_reader_thread, nullptr, Reader, nullptr) != 0) {
    LogInput("reader thread not started");
    return false;
  }
  s_running.store(true, std::memory_order_release);
  return true;
}

bool TakeFrame(InputFrame *out) {
  memset(out, 0, sizeof(*out));
  const uint64_t now = NowUs();
  out->now_us = now;
  if (!s_running.load(std::memory_order_acquire) ||
      now - s_alive_us.load(std::memory_order_acquire) > kStaleUs)
    return false;
  if (now - s_last_take_us.exchange(now, std::memory_order_relaxed) >
      kTakeGapUs)
    DiscardPending();
  uint64_t words[kWords];
  for (int word = 0; word < kWords; ++word) {
    words[word] = s_held[word].load(std::memory_order_relaxed) |
                  s_pressed[word].exchange(0, std::memory_order_relaxed);
  }
  memcpy(out->down, words, sizeof(out->down));
  out->mouse_dx = s_dx.exchange(0, std::memory_order_relaxed);
  out->mouse_dy = s_dy.exchange(0, std::memory_order_relaxed);
  out->wheel_v = ClampToInt16(s_wheel.exchange(0, std::memory_order_relaxed));
  out->wheel_h = ClampToInt16(s_tilt.exchange(0, std::memory_order_relaxed));
  return true;
}

void InputDiscard() { DiscardPending(); }

void InputStop() {
  if (!s_running.load(std::memory_order_acquire))
    return;
  s_stop.store(true, std::memory_order_release);
  s_running.store(false, std::memory_order_release);
  pthread_join(s_reader_thread, nullptr);
  for (auto &word : s_held)
    word.store(0, std::memory_order_relaxed);
  DiscardPending();
  LogInput("input stopped");
}

}
