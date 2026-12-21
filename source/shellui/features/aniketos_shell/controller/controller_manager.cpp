/* Copyright (C) 2026 AniketosHEN */
#include "aniketos_shell/controller/controller_manager.hpp"

#include "aniketos_shell/input/pad_reader.hpp"
#include "aniketos_ui/monotonic_clock.hpp"
#include "hooked_funcs.hpp"
#include "x5guard/diag.hpp"
#include <atomic>
#include <cmath>
#include <cstring>
#include <mutex>
#include <pthread.h>

extern "C" {
int sceUserServiceGetUserName(int user_id, char *name, size_t size);
int scePadGetHandle(int user_id, int type, int index);
int scePadGetControllerInformation(int handle, void *info);
}

namespace AniketosHEN::Controller {
namespace {

constexpr int kInfoSize = 28;
constexpr int kOffTouchDensity = 0x00;
constexpr int kOffTouchWidth = 0x04;
constexpr int kOffTouchHeight = 0x06;
constexpr int kOffDeadzoneLeft = 0x08;
constexpr int kOffDeadzoneRight = 0x09;
constexpr int kOffConnectionType = 0x0A;
constexpr int kOffConnectedCount = 0x0B;
constexpr int kOffConnected = 0x0C;
constexpr int kOffDeviceClass = 0x10;

constexpr unsigned char kGuard = 0xCC;
constexpr int kBufferBytes = 128;
constexpr int kPollMillis = 1000;

std::atomic<bool> s_started{false};

std::mutex s_mutex;
ControllerInfo s_snapshot;

struct InformationFields {
  float density = 0.0f;
  uint16_t width = 0;
  uint16_t height = 0;
  uint32_t device_class = 0;
};

int read_information(int handle, unsigned char *buffer) {
  std::memset(buffer, kGuard, kBufferBytes);
  return scePadGetControllerInformation(handle, buffer);
}

int written_extent(const unsigned char *buffer) {
  for (int i = kBufferBytes - 1; i >= 0; --i)
    if (buffer[i] != kGuard)
      return i + 1;
  return -1;
}

InformationFields decode(const unsigned char *buffer) {
  InformationFields fields;
  std::memcpy(&fields.density, buffer + kOffTouchDensity,
              sizeof(fields.density));
  std::memcpy(&fields.width, buffer + kOffTouchWidth, sizeof(fields.width));
  std::memcpy(&fields.height, buffer + kOffTouchHeight, sizeof(fields.height));
  std::memcpy(&fields.device_class, buffer + kOffDeviceClass,
              sizeof(fields.device_class));
  return fields;
}

bool plausible_touchpad(uint16_t width, uint16_t height, float density) {
  if (width == 0 && height == 0)
    return true;
  if (width < 128 || height < 128 || width > 8192 || height > 8192)
    return false;
  return std::isfinite(density) && density > 0.0f && density < 4096.0f;
}

bool validate_layout(int handle) {
  const auto note = [](bool ok, const std::string &detail) {
    X5Guard::Diag::Note(X5Guard::Diag::Kind::Pattern,
                        "ScePadControllerInformation layout", ok, detail,
                        "Controller");
  };
  unsigned char buffer[kBufferBytes];
  const int result = read_information(handle, buffer);
  if (result != 0) {
    note(false, "layout probe call failed");
    return false;
  }
  const int extent = written_extent(buffer);
  if (extent != kInfoSize) {
    note(false, "unexpected written size");
    return false;
  }

  const InformationFields fields = decode(buffer);
  if (!plausible_touchpad(fields.width, fields.height, fields.density)) {
    note(false, "implausible touchpad size");
    return false;
  }
  if (buffer[kOffConnected] > 1 || buffer[kOffConnectedCount] > 16 ||
      fields.device_class > 0x0f) {
    note(false, "implausible connected/count/class bytes");
    return false;
  }

  note(true, std::string());
  return true;
}

bool foreground_user(int &user_id) {
  user_id = -1;
  return sceUserServiceGetForegroundUser(&user_id) == 0 && user_id >= 0;
}

int acquire_handle() {
  const int borrowed = AniketosShell::Input::ActivePadHandle();
  if (borrowed >= 0)
    return borrowed;
  int user_id = -1;
  if (!foreground_user(user_id))
    return -1;
  return scePadGetHandle(user_id, 0, 0);
}

void fill_user(ControllerInfo &info) {
  int user_id = -1;
  if (!foreground_user(user_id))
    return;
  info.user_id = user_id;
  info.user_valid = true;
  char name[64]{};
  if (sceUserServiceGetUserName(user_id, name, sizeof(name)) == 0 &&
      name[0] != '\0')
    info.user_name = name;
}

bool sample_pad(int handle, ControllerInfo &info) {
  unsigned char buffer[kBufferBytes];
  if (read_information(handle, buffer) != 0 ||
      written_extent(buffer) != kInfoSize)
    return false;

  const InformationFields fields = decode(buffer);
  info.backend_ready = true;
  info.handle = handle;
  info.connected = buffer[kOffConnected] != 0;
  info.connected_count = buffer[kOffConnectedCount];

  info.device_class = fields.device_class <= 9
                          ? static_cast<ControllerClass>(fields.device_class)
                          : ControllerClass::Unknown;

  info.touchpad_width = fields.width;
  info.touchpad_height = fields.height;
  info.touchpad_state = (fields.width && fields.height)
                            ? Availability::Verified
                            : Availability::Unavailable;

  info.deadzone_left = buffer[kOffDeadzoneLeft];
  info.deadzone_right = buffer[kOffDeadzoneRight];
  info.deadzone_state = Availability::Verified;

  info.connection_type_raw = buffer[kOffConnectionType];

  fill_user(info);
  return true;
}

void publish(const ControllerInfo &info) {
  std::lock_guard<std::mutex> lock(s_mutex);
  s_snapshot = info;
}

void publish_disconnected(bool backend_ready) {
  ControllerInfo empty;
  empty.backend_ready = backend_ready;
  publish(empty);
}

void *worker(void *) {
  int validated_handle = -1;
  bool backend_ready = false;
  bool last_connected = false;
  bool published_any = false;

  for (;;) {
    const int handle = acquire_handle();

    if (handle < 0) {
      if (last_connected || !published_any) {
        publish_disconnected(backend_ready);
        last_connected = false;
        published_any = true;
      }
      validated_handle = -1;
      backend_ready = false;
      AniketosUI::SleepMs(kPollMillis);
      continue;
    }

    if (handle != validated_handle) {
      if (!validate_layout(handle)) {
        validated_handle = -1;
        backend_ready = false;
        publish_disconnected(false);
        last_connected = false;
        published_any = true;
        AniketosUI::SleepMs(kPollMillis * 3);
        continue;
      }
      validated_handle = handle;
      backend_ready = true;
    }

    ControllerInfo next;
    if (!sample_pad(handle, next)) {
      validated_handle = -1;
      AniketosUI::SleepMs(kPollMillis);
      continue;
    }

    publish(next);
    last_connected = next.connected;
    published_any = true;
    AniketosUI::SleepMs(kPollMillis);
  }
}

}

bool Start() {
  bool expected = false;
  if (!s_started.compare_exchange_strong(expected, true))
    return true;
  pthread_t thread{};
  if (pthread_create(&thread, nullptr, worker, nullptr) != 0) {
    s_started.store(false, std::memory_order_release);
    X5Guard::Diag::FeatureOff("Controller",
                              "controller worker thread not created");
    return false;
  }
  pthread_detach(thread);
  return true;
}

ControllerInfo GetSnapshot() {
  std::lock_guard<std::mutex> lock(s_mutex);
  return s_snapshot;
}

}
