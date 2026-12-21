/* Copyright (C) 2026 AniketosHEN */
#include "aniketos_shell/controller/controller_tools.hpp"

#include "aniketos_shell/input/pad_reader.hpp"
#include "aniketos_ui/monotonic_clock.hpp"
#include "hooked_funcs.hpp"
#include <algorithm>
#include <cstring>

struct ScePadLightBarParam {
  uint8_t red;
  uint8_t green;
  uint8_t blue;
  uint8_t reserved;
};

extern "C" {
int scePadOpen(int user_id, int type, int index, const void *param);
int scePadClose(int handle);
int scePadSetLightBar(int handle, const ScePadLightBarParam *param);
int scePadResetLightBar(int handle);
int scePadSetVibration(int handle, const uint8_t *motors);
int scePadSetVibrationMode(int handle, int mode);
int scePadGetDeviceId(int handle, void *device_id);
int scePadSetUserNumber(uint32_t device_id, int number);
int scePadSetLightBarBaseBrightness(uint32_t device_id, int level);
int sceUserServiceGetUserNumber(int user_id, int *number);
int sceUserServiceGetLightBarBaseBrightness(int user_id, int *level);
}

namespace {

using AniketosUI::MonotonicMs;

ControllerAnimation s_animation = ControllerAnimation::Off;
uint64_t s_last_animation_ms = 0;
bool s_lightbar_ours = false;
ScePadLightBarParam s_lightbar_last{0, 0, 0, 0};
bool s_saved_color_applied = false;
uint64_t s_saved_color_attempt_ms = 0;

PlayerLedAnimation s_led_animation = PlayerLedAnimation::Off;
uint64_t s_led_next_ms = 0;
int s_led_phase = 0;

int &custom_channel(bool color_b, uint8_t channel) {
  if (color_b) {
    switch (channel) {
    case 0: return g_settings.controller_custom_b_r;
    case 1: return g_settings.controller_custom_b_g;
    default: return g_settings.controller_custom_b_b;
    }
  }
  switch (channel) {
  case 0: return g_settings.controller_custom_a_r;
  case 1: return g_settings.controller_custom_a_g;
  default: return g_settings.controller_custom_a_b;
  }
}

struct PadLease {
  int handle{-1};
  bool borrowed{};
  ~PadLease() {
    if (handle >= 0 && !borrowed)
      (void)scePadClose(handle);
  }
};

PadLease open_active_pad() {
  const int borrowed = AniketosShell::Input::ActivePadHandle();
  if (borrowed >= 0)
    return {borrowed, true};
  int user_id = -1;
  if (sceUserServiceGetForegroundUser(&user_id) != 0 || user_id < 0)
    return {};
  const int handle = scePadOpen(user_id, 0, 0, nullptr);
  return {handle, false};
}

uint8_t blend(uint8_t from, uint8_t to, uint8_t amount) {
  return static_cast<uint8_t>((static_cast<uint16_t>(from) * (255 - amount) +
                               static_cast<uint16_t>(to) * amount) /
                              255);
}

void rainbow(uint8_t hue, uint8_t &red, uint8_t &green, uint8_t &blue) {
  const uint8_t sector = hue / 43;
  const uint8_t offset = static_cast<uint8_t>((hue - sector * 43) * 6);
  const uint8_t rise = offset;
  const uint8_t fall = 255 - offset;
  switch (sector) {
  case 0: red = 255; green = rise; blue = 0; break;
  case 1: red = fall; green = 255; blue = 0; break;
  case 2: red = 0; green = 255; blue = rise; break;
  case 3: red = 0; green = fall; blue = 255; break;
  case 4: red = rise; green = 0; blue = 255; break;
  default: red = 255; green = 0; blue = fall; break;
  }
}

struct RumbleStep {
  uint8_t large;
  uint8_t small;
  uint16_t ms;
};

constexpr RumbleStep kShort[] = {{255, 255, 180}};
constexpr RumbleStep kLong[] = {{255, 255, 1200}};
constexpr RumbleStep kHeartbeat[] = {
    {255, 120, 110}, {0, 0, 110}, {200, 90, 110}, {0, 0, 520},
    {255, 120, 110}, {0, 0, 110}, {200, 90, 110}};
constexpr RumbleStep kLight[] = {{0, 255, 700}};
constexpr RumbleStep kHeavy[] = {{255, 0, 700}};
constexpr RumbleStep kWave[] = {
    {60, 60, 120},  {120, 120, 120}, {190, 190, 120}, {255, 255, 160},
    {190, 190, 120}, {120, 120, 120}, {60, 60, 120}};

const RumbleStep *s_rumble = nullptr;
size_t s_rumble_length = 0;
size_t s_rumble_index = 0;
uint64_t s_rumble_step_end_ms = 0;
int s_vibration_mode_handle = -1;
constexpr int kVibrationMode = 2;

template <size_t Length> void select_rumble(const RumbleStep (&steps)[Length]) {
  s_rumble = steps;
  s_rumble_length = Length;
}

bool send_rumble(uint8_t large, uint8_t small) {
  const PadLease pad = open_active_pad();
  if (pad.handle < 0)
    return false;
  if (large || small || s_vibration_mode_handle != pad.handle) {
    (void)scePadSetVibrationMode(pad.handle, kVibrationMode);
    s_vibration_mode_handle = pad.borrowed ? pad.handle : -1;
  }
  const int strength =
      std::clamp(g_settings.controller_vibration_strength, 0, 100);
  const uint8_t motors[2] = {static_cast<uint8_t>(large * strength / 100),
                             static_cast<uint8_t>(small * strength / 100)};
  const int result = scePadSetVibration(pad.handle, motors);
  return result == 0;
}

void tick_rumble() {
  if (!s_rumble)
    return;
  const uint64_t now = MonotonicMs();
  if (now < s_rumble_step_end_ms)
    return;
  if (++s_rumble_index >= s_rumble_length) {
    s_rumble = nullptr;
    (void)send_rumble(0, 0);
    return;
  }
  const RumbleStep &step = s_rumble[s_rumble_index];
  s_rumble_step_end_ms = now + step.ms;
  (void)send_rumble(step.large, step.small);
}

constexpr ScePadLightBarParam kPlayerColors[4] = {
    {0, 0, 255, 0}, {255, 0, 0, 0}, {0, 255, 0, 0}, {255, 0, 255, 0}};

void restore_lightbar_after_player_change() {
  ScePadLightBarParam color = s_lightbar_last;
  if (!s_lightbar_ours) {
    int user_id = -1;
    int number = 1;
    if (sceUserServiceGetForegroundUser(&user_id) != 0 || user_id < 0 ||
        sceUserServiceGetUserNumber(user_id, &number) != 0)
      number = 1;
    color = kPlayerColors[std::clamp(number, 1, 4) - 1];
  }
  const PadLease pad = open_active_pad();
  if (pad.handle < 0)
    return;
  (void)scePadSetLightBar(pad.handle, &color);
}

bool read_active_device_id(uint32_t &device_id) {
  const PadLease pad = open_active_pad();
  if (pad.handle < 0)
    return false;
  unsigned char buffer[16] = {};
  if (scePadGetDeviceId(pad.handle, buffer) != 0)
    return false;
  std::memcpy(&device_id, buffer, sizeof(device_id));
  return true;
}

bool apply_player_number(int player) {
  uint32_t device = 0;
  if (!read_active_device_id(device))
    return false;
  const int result = scePadSetUserNumber(device, std::clamp(player, 1, 4));
  restore_lightbar_after_player_change();
  return result == 0;
}

bool apply_brightness(int level) {
  uint32_t device = 0;
  if (!read_active_device_id(device))
    return false;
  const int result =
      scePadSetLightBarBaseBrightness(device, std::clamp(level, 0, 2));
  return result == 0;
}

void tick_player_leds() {
  if (s_led_animation == PlayerLedAnimation::Off)
    return;
  const uint64_t now = MonotonicMs();
  if (now < s_led_next_ms)
    return;
  switch (s_led_animation) {
  case PlayerLedAnimation::Chase:
    s_led_phase = (s_led_phase + 1) % 6;
    (void)apply_player_number(s_led_phase < 4 ? s_led_phase + 1
                                              : 7 - s_led_phase);
    s_led_next_ms = now + 260;
    break;
  case PlayerLedAnimation::Countdown:
    s_led_phase = (s_led_phase + 1) % 4;
    (void)apply_player_number(4 - s_led_phase);
    s_led_next_ms = now + 700;
    break;
  case PlayerLedAnimation::Blink:
    s_led_phase = (s_led_phase + 1) % 2;
    (void)apply_player_number(s_led_phase ? 4 : 1);
    s_led_next_ms = now + 400;
    break;
  case PlayerLedAnimation::Off:
    break;
  }
}

bool set_lightbar(uint8_t red, uint8_t green, uint8_t blue) {
  const PadLease pad = open_active_pad();
  if (pad.handle < 0)
    return false;
  const ScePadLightBarParam lightbar{red, green, blue, 0};
  if (scePadSetLightBar(pad.handle, &lightbar) != 0)
    return false;
  s_lightbar_ours = true;
  s_lightbar_last = lightbar;
  return true;
}

bool reset_lightbar() {
  const PadLease pad = open_active_pad();
  if (pad.handle < 0)
    return false;
  if (scePadResetLightBar(pad.handle) != 0)
    return false;
  s_lightbar_ours = false;
  return true;
}

void tick_animation() {
  if (s_animation == ControllerAnimation::Off)
    return;
  const uint64_t now = MonotonicMs();
  if (now - s_last_animation_ms < 60)
    return;
  s_last_animation_ms = now;

  uint8_t red = 0, green = 0, blue = 0;
  const uint8_t phase = static_cast<uint8_t>((now / 12) & 0xff);
  const uint8_t triangle = phase < 128 ? phase * 2 : (255 - phase) * 2;
  switch (s_animation) {
  case ControllerAnimation::Breathe:
    red = blend(4, controller_get_custom_channel(false, 0), triangle);
    green = blend(4, controller_get_custom_channel(false, 1), triangle);
    blue = blend(4, controller_get_custom_channel(false, 2), triangle);
    break;
  case ControllerAnimation::Pulse:
    red = blend(controller_get_custom_channel(false, 0),
                controller_get_custom_channel(true, 0), triangle);
    green = blend(controller_get_custom_channel(false, 1),
                  controller_get_custom_channel(true, 1), triangle);
    blue = blend(controller_get_custom_channel(false, 2),
                 controller_get_custom_channel(true, 2), triangle);
    break;
  case ControllerAnimation::Rainbow:
    rainbow(static_cast<uint8_t>(now / 8), red, green, blue);
    break;
  case ControllerAnimation::Spectrum:
    rainbow(static_cast<uint8_t>(now / 3), red, green, blue);
    break;
  case ControllerAnimation::NeonWave:
    red = blend(20, 180, triangle);
    green = blend(20, 40, triangle);
    blue = blend(100, 255, triangle);
    break;
  case ControllerAnimation::Off:
    return;
  }
  (void)set_lightbar(red, green, blue);
}

}

void controller_set_custom_channel(bool color_b, uint8_t channel,
                                   uint8_t value) {
  if (channel < 3)
    custom_channel(color_b, channel) = value;
}

uint8_t controller_get_custom_channel(bool color_b, uint8_t channel) {
  return channel < 3 ? static_cast<uint8_t>(custom_channel(color_b, channel))
                     : 0;
}

bool controller_apply_custom_color(bool color_b) {
  s_animation = ControllerAnimation::Off;
  return set_lightbar(controller_get_custom_channel(color_b, 0),
                      controller_get_custom_channel(color_b, 1),
                      controller_get_custom_channel(color_b, 2));
}

void controller_start_animation(ControllerAnimation animation) {
  s_animation = animation;
  s_last_animation_ms = 0;
}

void controller_stop_animation() {
  s_animation = ControllerAnimation::Off;
  (void)reset_lightbar();
}

ControllerAnimation controller_get_animation() { return s_animation; }

bool controller_vibrate(VibrationPattern pattern) {
  switch (pattern) {
  case VibrationPattern::Short: select_rumble(kShort); break;
  case VibrationPattern::Long: select_rumble(kLong); break;
  case VibrationPattern::Heartbeat: select_rumble(kHeartbeat); break;
  case VibrationPattern::Light: select_rumble(kLight); break;
  case VibrationPattern::Heavy: select_rumble(kHeavy); break;
  case VibrationPattern::Wave: select_rumble(kWave); break;
  }
  s_rumble_index = 0;
  s_rumble_step_end_ms = MonotonicMs() + s_rumble[0].ms;
  const bool sent = send_rumble(s_rumble[0].large, s_rumble[0].small);
  if (!sent)
    s_rumble = nullptr;
  return sent;
}

bool controller_set_player_leds(int player) {
  if (s_led_animation != PlayerLedAnimation::Off)
    return true;
  return apply_player_number(player);
}

bool controller_set_light_brightness(int level) {
  return apply_brightness(level);
}

void controller_start_player_led_animation(PlayerLedAnimation animation) {
  s_led_animation = animation;
  s_led_phase = 0;
  s_led_next_ms = 0;
}

PlayerLedAnimation controller_get_player_led_animation() {
  return s_led_animation;
}

bool controller_restore_player_leds() {
  s_led_animation = PlayerLedAnimation::Off;
  int user_id = -1;
  int number = 1;
  int level = 0;
  if (sceUserServiceGetForegroundUser(&user_id) != 0 || user_id < 0)
    return false;
  if (sceUserServiceGetUserNumber(user_id, &number) != 0 || number < 1)
    number = 1;
  if (sceUserServiceGetLightBarBaseBrightness(user_id, &level) != 0)
    level = 0;
  const bool leds = apply_player_number(number);
  return apply_brightness(level) && leds;
}

void controller_stop_vibration() {
  s_rumble = nullptr;
  (void)send_rumble(0, 0);
}

void controller_tick() {
  if (!s_saved_color_applied && g_settings.controller_lightbar_custom &&
      s_animation == ControllerAnimation::Off) {
    if (s_lightbar_ours) {
      s_saved_color_applied = true;
    } else {
      const uint64_t now = MonotonicMs();
      if (!s_saved_color_attempt_ms || now - s_saved_color_attempt_ms >= 1000) {
        s_saved_color_attempt_ms = now;
        if (set_lightbar(controller_get_custom_channel(false, 0),
                         controller_get_custom_channel(false, 1),
                         controller_get_custom_channel(false, 2)))
          s_saved_color_applied = true;
      }
    }
  }
  tick_animation();
  tick_rumble();
  tick_player_leds();
}
