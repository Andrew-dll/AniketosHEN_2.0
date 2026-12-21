/* Copyright (C) 2026 AniketosHEN */
#pragma once

#include <cstdint>

enum class ControllerAnimation : uint8_t {
  Off,
  Breathe,
  Pulse,
  Rainbow,
  Spectrum,
  NeonWave,
};

void controller_set_custom_channel(bool color_b, uint8_t channel, uint8_t value);
uint8_t controller_get_custom_channel(bool color_b, uint8_t channel);
bool controller_apply_custom_color(bool color_b);
void controller_start_animation(ControllerAnimation animation);
void controller_stop_animation();
ControllerAnimation controller_get_animation();
void controller_tick();

enum class VibrationPattern : uint8_t { Short, Long, Heartbeat, Light, Heavy, Wave };
bool controller_vibrate(VibrationPattern pattern);
void controller_stop_vibration();

enum class PlayerLedAnimation : uint8_t { Off, Chase, Countdown, Blink };
bool controller_set_player_leds(int player);
bool controller_set_light_brightness(int level);
void controller_start_player_led_animation(PlayerLedAnimation animation);
PlayerLedAnimation controller_get_player_led_animation();
bool controller_restore_player_leds();
