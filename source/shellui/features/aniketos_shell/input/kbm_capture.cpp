#include "aniketos_shell/input/kbm_capture.hpp"

#include "aniketos_shell/input/mouse_control.hpp"
#include "aniketos_ui/mono_reflect.hpp"
#include "aniketos_ui/mono_symbols.hpp"
#include "aniketos_ui/monotonic_clock.hpp"
#include "external_symbols.hpp"
#include "hooked_funcs.hpp"
#include "x5guard/diag.hpp"

#include <aniketos/kbm_engine.hpp>
#include <cstdint>
#include <cstring>
#include <string>

namespace KbmCapture {
namespace {

namespace kbm = aniketos::kbm;

using AniketosUI::MonotonicMs;

constexpr const char *kImage = "Sce.PlayStation.Ime";
constexpr const char *kSpace = "Sce.PlayStation.Core.Ime";
constexpr uint32_t kKeycodeDown = 0x1f;
constexpr uint32_t kKeycodeUp = 0x20;
constexpr uint32_t kDisconnection = 0x23;
constexpr uint32_t kAbort = 0x24;
constexpr uint32_t kModifierShift = 8;
constexpr Input kEscape = 0x29;
constexpr Input kModifierFirst = 0xe0;
constexpr Input kModifierLast = 0xe7;
constexpr uint64_t kUnpolledMs = 3000;
constexpr uint64_t kEscapeCancelMs = 1000;
constexpr int kMaxEventsPerPoll = 64;
constexpr int kParamBufferBytes = 64;
constexpr int kEventBufferBytes = 256;
constexpr int kMaxFieldBytes = 8;

struct Api {
  int (*open)(void *param, uint64_t *accessor) = nullptr;
  int (*get_event)(uint64_t accessor, void *event) = nullptr;
  int (*close)(uint64_t accessor) = nullptr;
  int user_offset = -1;
  int option_offset = -1;
  int identifier_offset = -1;
  int event_id_offset = -1;
  int keycode_offset = -1;
  int status_offset = -1;
};

Api s_api;
bool s_api_tried = false;
bool s_api_ready = false;

MonoClass *class_named(MonoImage *image, const char *name) {
  MonoClass *klass = mono_class_from_name(image, kSpace, name);
  X5Guard::Diag::Note(X5Guard::Diag::Kind::Class, name, klass != nullptr,
                      kSpace);
  return klass;
}

int offset_of(MonoClass *klass, const char *first, const char *name) {
  MonoClassField *base = mono_class_get_field_from_name(klass, first);
  MonoClassField *field = mono_class_get_field_from_name(klass, name);
  X5Guard::Diag::Note(
      X5Guard::Diag::Kind::Field, name, base && field,
      std::string(mono_class_get_name(klass)) +
          (base ? "" : ", base field missing"));
  if (!base || !field)
    return -1;
  return static_cast<int>(mono_field_get_offset(field)) -
         static_cast<int>(mono_field_get_offset(base));
}

void *internal_call(MonoClass *klass, const char *name, int parameters) {
  static void *(*lookup)(MonoMethod *) = nullptr;
  if (!lookup) {
    lookup = reinterpret_cast<decltype(lookup)>(
        libmono_symbol("mono_lookup_internal_call"));
  }
  MonoMethod *method =
      klass ? mono_class_get_method_from_name(klass, name, parameters)
            : nullptr;
  void *native = method && lookup ? lookup(method) : nullptr;
  const char *detail = !method   ? "method missing"
                       : !lookup ? "mono_lookup_internal_call missing"
                                 : "no internal call bound";
  X5Guard::Diag::Note(X5Guard::Diag::Kind::Method, name, native != nullptr,
                      detail);
  return native;
}

void load_api() {
  MonoImage *image = AniketosUI::Reflect::LoadedImage(kImage);
  if (!image)
    return;
  s_api_tried = true;
  X5Guard::Diag::Scope scope("KbmCapture");
  MonoClass *controller = class_named(image, "ImeKbController");
  MonoClass *param = class_named(image, "ImeKeyboardParamInternal");
  MonoClass *event = class_named(image, "ImeEventNative");
  if (!controller || !param || !event) {
    X5Guard::Diag::FeatureOff("KbmCapture", "IME keyboard classes missing");
    return;
  }
  s_api.open = reinterpret_cast<decltype(s_api.open)>(
      internal_call(controller, "KbdOpenNative", 2));
  s_api.get_event = reinterpret_cast<decltype(s_api.get_event)>(
      internal_call(controller, "KbdGetEventNative", 2));
  s_api.close = reinterpret_cast<decltype(s_api.close)>(
      internal_call(controller, "KbdCloseNative", 1));
  s_api.user_offset = offset_of(param, "UserId", "UserId");
  s_api.option_offset = offset_of(param, "UserId", "Option");
  s_api.identifier_offset = offset_of(param, "UserId", "identifier");
  s_api.event_id_offset = offset_of(event, "Id", "Id");
  s_api.keycode_offset = offset_of(event, "Id", "KeycodeKeycode");
  s_api.status_offset = offset_of(event, "Id", "KeycodeStatus");
  const auto fits = [](int offset, int size) {
    return offset >= 0 && offset <= size - kMaxFieldBytes;
  };
  s_api_ready = s_api.open && s_api.get_event && s_api.close &&
                fits(s_api.user_offset, kParamBufferBytes) &&
                fits(s_api.option_offset, kParamBufferBytes) &&
                fits(s_api.identifier_offset, kParamBufferBytes) &&
                fits(s_api.event_id_offset, kEventBufferBytes) &&
                fits(s_api.keycode_offset, kEventBufferBytes) &&
                fits(s_api.status_offset, kEventBufferBytes);
  if (!s_api_ready) {
    X5Guard::Diag::FeatureOff(
        "KbmCapture", "keyboard internal calls or field offsets missing");
  }
}

template <typename T>
void write_value(uint8_t *buffer, int offset, T value) {
  std::memcpy(buffer + offset, &value, sizeof(T));
}

template <typename T> T read_value(const uint8_t *buffer, int offset) {
  T value{};
  std::memcpy(&value, buffer + offset, sizeof(T));
  return value;
}

bool s_session = false;
uint64_t s_accessor = 0;
uint64_t s_deadline_ms = 0;
uint64_t s_polled_ms = 0;
uint32_t s_modifiers = 0;
uint8_t s_held[kbm::kInputBytes] = {};
Result s_result{};
Input s_candidate = kbm::kInputNone;
uint64_t s_candidate_ms = 0;

bool is_held(Input input) {
  return (s_held[input >> 3] & (1u << (input & 7))) != 0;
}

void set_held(Input input, bool on) {
  if (on) {
    s_held[input >> 3] |= static_cast<uint8_t>(1u << (input & 7));
  } else {
    s_held[input >> 3] &= static_cast<uint8_t>(~(1u << (input & 7)));
  }
}

bool is_modifier(Input input) {
  return input >= kModifierFirst && input <= kModifierLast;
}

void close_keyboard() {
  if (!s_accessor)
    return;
  (void)s_api.close(s_accessor);
  s_accessor = 0;
}

bool open_keyboard() {
  if (s_accessor)
    return true;
  if (!s_api_tried)
    load_api();
  if (!s_api_ready)
    return false;
  int user = -1;
  if (sceUserServiceGetForegroundUser(&user) != 0 || user < 0)
    return false;
  alignas(8) uint8_t param[kParamBufferBytes] = {};
  write_value<int32_t>(param, s_api.user_offset, user);
  write_value<uint32_t>(param, s_api.option_offset, 0);
  write_value<uint64_t>(param, s_api.identifier_offset,
                        reinterpret_cast<uint64_t>(&s_accessor));
  uint64_t accessor = 0;
  const int result = s_api.open(param, &accessor);
  if (result != 0 || !accessor)
    return false;
  s_accessor = accessor;
  return true;
}

void fill_held_modifiers(Input except, Input out[kbm::kMaxModifiers]) {
  int count = 0;
  for (Input key = kModifierFirst; key <= kModifierLast; ++key) {
    if (key != except && is_held(key) && count < kbm::kMaxModifiers)
      out[count++] = key;
  }
  for (; count < kbm::kMaxModifiers; ++count)
    out[count] = kbm::kInputNone;
}

void stop_listening() {
  close_keyboard();
  MouseControl::SetCaptureSink(nullptr);
  std::memset(s_held, 0, sizeof(s_held));
  s_modifiers = 0;
  s_candidate = kbm::kInputNone;
  s_candidate_ms = 0;
}

void finish(State state, Input input) {
  s_result = Result{state, input, {}};
  if (state == State::Captured)
    fill_held_modifiers(input, s_result.modifiers);
  stop_listening();
}

bool waiting() { return s_session && s_result.state == State::None; }

void on_down(Input input, uint64_t now) {
  if (input == kbm::kInputNone || input >= kbm::kInputCount || is_held(input))
    return;
  set_held(input, true);
  if (!waiting())
    return;
  if (is_modifier(input) || input == kEscape) {
    if (s_candidate == kbm::kInputNone) {
      s_candidate = input;
      s_candidate_ms = now;
    }
    return;
  }
  finish(State::Captured, input);
}

void on_up(Input input) {
  if (input == kbm::kInputNone || input >= kbm::kInputCount || !is_held(input))
    return;
  set_held(input, false);
  if (input != s_candidate)
    return;
  s_candidate = kbm::kInputNone;
  if (waiting())
    finish(State::Captured, input);
}

void on_notch(Input input, uint64_t now) {
  on_down(input, now);
  set_held(input, false);
}

void follow_modifiers(uint32_t status, uint64_t now) {
  const uint32_t mods = (status >> kModifierShift) & 0xff;
  const uint32_t changed = mods ^ s_modifiers;
  s_modifiers = mods;
  for (int bit = 0; bit < 8; ++bit) {
    if (!(changed & (1u << bit)))
      continue;
    const Input key = static_cast<Input>(kModifierFirst + bit);
    if (mods & (1u << bit)) {
      on_down(key, now);
    } else {
      on_up(key);
      if (!waiting())
        return;
    }
  }
}

void release_all_held() {
  s_candidate = kbm::kInputNone;
  for (int input = 0; input < kbm::kInputCount; ++input) {
    const Input key = static_cast<Input>(input);
    if (is_held(key))
      on_up(key);
  }
  s_modifiers = 0;
}

void read_keyboard(uint64_t now) {
  for (int polled = 0; s_accessor && polled < kMaxEventsPerPoll; ++polled) {
    alignas(8) uint8_t event[kEventBufferBytes] = {};
    const int got = s_api.get_event(s_accessor, event);
    if (got <= 0) {
      if (got < 0) {
        s_accessor = 0;
        release_all_held();
      }
      return;
    }
    const uint32_t id = read_value<uint32_t>(event, s_api.event_id_offset);
    const uint32_t keycode =
        read_value<uint32_t>(event, s_api.keycode_offset) & 0xffff;
    const uint32_t status = read_value<uint32_t>(event, s_api.status_offset);
    if (id == kKeycodeDown || id == kKeycodeUp) {
      follow_modifiers(status, now);
      if (!waiting())
        return;
      const Input key = keycode < 0x100 ? static_cast<Input>(keycode)
                                        : kbm::kInputNone;
      if (id == kKeycodeDown)
        on_down(key, now);
      else
        on_up(key);
    } else if (id == kDisconnection) {
      release_all_held();
    } else if (id == kAbort) {
      close_keyboard();
      release_all_held();
      if (waiting())
        finish(State::Cancelled, kbm::kInputNone);
    }
  }
}

void mouse_sink(uint32_t buttons, uint32_t went_down, int wheel, int tilt) {
  const uint64_t now = MonotonicMs();
  for (int bit = 0; bit < 8; ++bit) {
    const Input button = static_cast<Input>(kbm::kMouseButtonFirst + bit);
    if (went_down & (1u << bit))
      on_down(button, now);
    if (!(buttons & (1u << bit)))
      on_up(button);
  }
  if (wheel)
    on_notch(wheel > 0 ? kbm::kWheelUp : kbm::kWheelDown, now);
  if (tilt)
    on_notch(tilt > 0 ? kbm::kWheelRight : kbm::kWheelLeft, now);
}

void end_session() {
  stop_listening();
  s_session = false;
}

}

bool BeginCapture(uint32_t timeout_ms) {
  stop_listening();
  s_session = true;
  s_result = Result{};
  s_polled_ms = MonotonicMs();
  s_deadline_ms = s_polled_ms + timeout_ms;
  MouseControl::SetCaptureSink(&mouse_sink);
  return open_keyboard();
}

Result PollCapture() {
  s_polled_ms = MonotonicMs();
  return s_session ? s_result : Result{State::Cancelled, kbm::kInputNone, {}};
}

void EndCapture() {
  if (s_session)
    end_session();
}

void Tick() {
  if (!s_session)
    return;
  const uint64_t now = MonotonicMs();
  if (now - s_polled_ms > kUnpolledMs) {
    end_session();
    return;
  }
  if (!waiting())
    return;
  read_keyboard(now);
  if (!waiting())
    return;
  if (s_candidate == kEscape && now - s_candidate_ms >= kEscapeCancelMs)
    finish(State::Cancelled, kbm::kInputNone);
  else if (now >= s_deadline_ms)
    finish(State::TimedOut, kbm::kInputNone);
}

}
