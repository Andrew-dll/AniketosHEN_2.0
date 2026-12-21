#pragma once

#include "onion_cjson.hpp"

#include <algorithm>
#include <string>
#include <utility>
#include <vector>

namespace bt_audio_status {

constexpr size_t kReplyLimit = 3900;
constexpr int kUnloadWaitMs = 2000;
constexpr size_t kNameLimit = 48;
constexpr size_t kMaxSaved = 8;
constexpr size_t kMaxFound = 16;
constexpr int kVolumeStep = 5;

struct Device {
  std::string address;
  std::string name;
  bool current = false;
  bool operator==(const Device &) const = default;
};

struct Status {
  bool running = false;
  std::string state;
  std::string detail;
  std::string device;
  std::string codec;
  int battery = -1;
  int volume = -1;
  bool usb_adapter = false;
  std::vector<Device> saved;
  std::vector<Device> found;
};

inline bool address_ok(const std::string &address) {
  if (address.size() != 17)
    return false;
  for (size_t i = 0; i < address.size(); ++i) {
    const char c = address[i];
    if (i % 3 == 2) {
      if (c != ':')
        return false;
      continue;
    }
    const bool hex = (c >= '0' && c <= '9') || (c >= 'A' && c <= 'F') ||
                     (c >= 'a' && c <= 'f');
    if (!hex)
      return false;
  }
  return true;
}

inline std::string address_key(const std::string &address) {
  std::string key;
  key.reserve(address.size());
  for (char c : address) {
    if (c != ':')
      key += c;
  }
  return key;
}

inline std::string address_from_key(const std::string &key) {
  if (key.size() != 12)
    return std::string();
  std::string address;
  address.reserve(17);
  for (size_t i = 0; i < key.size(); ++i) {
    if (i > 0 && i % 2 == 0)
      address += ':';
    address += key[i];
  }
  return address_ok(address) ? address : std::string();
}

inline int volume_step(int percent, bool up) {
  const int current = std::clamp(percent, 0, 100);
  const int next = up ? (current / kVolumeStep + 1) * kVolumeStep
                      : ((current + kVolumeStep - 1) / kVolumeStep - 1) *
                            kVolumeStep;
  return std::clamp(next, 0, 100);
}

inline int volume_from_text(const std::string &text) {
  if (text.empty() || text.size() > 3)
    return -1;
  int value = 0;
  for (char c : text) {
    if (c < '0' || c > '9')
      return -1;
    value = value * 10 + (c - '0');
  }
  return value <= 100 ? value : -1;
}

inline std::string short_name(std::string name) {
  if (name.size() <= kNameLimit)
    return name;
  size_t end = kNameLimit;
  while (end > 0 && (static_cast<unsigned char>(name[end]) & 0xC0) == 0x80)
    --end;
  name.resize(end);
  return name;
}

inline std::vector<Device> devices_of(const cJSON *object, size_t limit) {
  std::vector<Device> devices;
  const cJSON *row = nullptr;
  cJSON_ArrayForEach(row, onion_cjson::item(object, "devices")) {
    if (devices.size() >= limit)
      break;
    Device device;
    device.address = onion_cjson::string_item(row, "addr", "");
    if (!address_ok(device.address))
      continue;
    device.name = short_name(onion_cjson::string_item(row, "name", ""));
    device.current = onion_cjson::int_item(row, "current", 0) != 0;
    devices.push_back(std::move(device));
  }
  return devices;
}

inline std::vector<Device> devices_from(const std::string &json, size_t limit) {
  onion_cjson::Root root(json);
  return devices_of(root.get(), limit);
}

namespace detail {

inline cJSON *rows(const std::vector<Device> &devices, size_t count) {
  cJSON *array = cJSON_CreateArray();
  const size_t total = std::min(count, devices.size());
  for (size_t i = 0; i < total; ++i) {
    const Device &device = devices[i];
    cJSON *row = cJSON_CreateObject();
    cJSON_AddStringToObject(row, "addr", device.address.c_str());
    cJSON_AddStringToObject(row, "name", device.name.c_str());
    if (device.current)
      cJSON_AddNumberToObject(row, "current", 1);
    cJSON_AddItemToArray(array, row);
  }
  return array;
}

inline std::string pack(const Status &status, size_t found) {
  cJSON *root = cJSON_CreateObject();
  cJSON_AddBoolToObject(root, "running", status.running);
  cJSON_AddStringToObject(root, "state", status.state.c_str());
  cJSON_AddStringToObject(root, "detail", short_name(status.detail).c_str());
  cJSON_AddStringToObject(root, "device", short_name(status.device).c_str());
  cJSON_AddStringToObject(root, "codec", short_name(status.codec).c_str());
  cJSON_AddNumberToObject(root, "battery", status.battery);
  cJSON_AddNumberToObject(root, "volume", status.volume);
  cJSON_AddBoolToObject(root, "usb", status.usb_adapter);
  cJSON *saved = cJSON_CreateObject();
  cJSON_AddItemToObject(saved, "devices", rows(status.saved, kMaxSaved));
  cJSON_AddItemToObject(root, "saved", saved);
  cJSON *seen = cJSON_CreateObject();
  cJSON_AddItemToObject(seen, "devices", rows(status.found, found));
  cJSON_AddItemToObject(root, "found", seen);
  return onion_cjson::print_owned(root);
}

}

inline std::string pack(const Status &status) {
  size_t found = std::min(status.found.size(), kMaxFound);
  std::string out = detail::pack(status, found);
  while (out.size() > kReplyLimit && found > 0)
    out = detail::pack(status, --found);
  return out;
}

inline bool unpack(const std::string &json, Status *status) {
  if (!status)
    return false;
  onion_cjson::Root root(json);
  if (!root || !cJSON_IsObject(root.get()) ||
      !cJSON_IsString(onion_cjson::item(root.get(), "state")))
    return false;
  Status out;
  out.running = onion_cjson::bool_item(root.get(), "running", false);
  out.state = onion_cjson::string_item(root.get(), "state", "");
  out.detail = onion_cjson::string_item(root.get(), "detail", "");
  out.device = onion_cjson::string_item(root.get(), "device", "");
  out.codec = onion_cjson::string_item(root.get(), "codec", "");
  out.battery = onion_cjson::int_item(root.get(), "battery", -1);
  out.volume =
      std::clamp(onion_cjson::int_item(root.get(), "volume", -1), -1, 100);
  out.usb_adapter = onion_cjson::bool_item(root.get(), "usb", false);
  out.saved = devices_of(onion_cjson::item(root.get(), "saved"), kMaxSaved);
  out.found = devices_of(onion_cjson::item(root.get(), "found"), kMaxFound);
  *status = std::move(out);
  return true;
}

}
