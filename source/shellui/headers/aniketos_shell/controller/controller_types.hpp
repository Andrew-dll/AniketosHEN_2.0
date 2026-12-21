/* Copyright (C) 2026 AniketosHEN */
#pragma once

#include <cstdint>
#include <string>

namespace AniketosHEN::Controller {

enum class Availability : uint8_t {
  Unavailable = 0,
  Verified,
};

enum class ControllerClass : uint8_t {
  StandardPad = 0,
  Guitar = 1,
  Drum = 2,
  DjTurntable = 3,
  DanceMat = 4,
  Navigation = 5,
  SteeringWheel = 6,
  Stick = 7,
  FlightStick = 8,
  Gun = 9,
  Unknown = 0xff,
};

struct ControllerInfo {
  bool backend_ready = false;

  bool connected = false;
  uint8_t connected_count = 0;
  int handle = -1;

  int user_id = -1;
  std::string user_name;
  bool user_valid = false;

  ControllerClass device_class = ControllerClass::Unknown;

  uint16_t touchpad_width = 0;
  uint16_t touchpad_height = 0;
  Availability touchpad_state = Availability::Unavailable;

  uint8_t deadzone_left = 0;
  uint8_t deadzone_right = 0;
  Availability deadzone_state = Availability::Unavailable;

  uint8_t connection_type_raw = 0;
};

}
