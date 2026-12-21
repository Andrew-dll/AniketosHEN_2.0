/* SPDX-License-Identifier: GPL-3.0-or-later
 *
 * The sample rules, the controller-information answer and the queued-read
 * rule in this file are ported from PoorDS4 0.2.0
 * (https://github.com/ItsBlurf/PoorDS4, commit aa568a5, by ItsBlurf,
 * GPL-3.0-or-later; payload/game_pad_bridge_main.c and
 * payload/wireless_ds4.c), which builds on Ghostcontrol by StonedModder
 * (https://github.com/StonedModder/Ghostcontrol-PS5-USB-Controller-Patcher).
 * PoorDS4's source files carry the notice "SPDX-License-Identifier:
 * GPL-3.0-or-later" and name no copyright holder beyond its NOTICE.md.
 */
#pragma once

#include <stddef.h>
#include <stdint.h>
#include <string.h>

namespace aniketos::ds4 {

struct PadTouch {
  uint16_t x, y;
  uint8_t finger;
  uint8_t reserved[3];
};

struct PadData {
  uint32_t buttons;
  uint8_t lx, ly, rx, ry;
  uint8_t l2, r2;
  uint16_t reserved0;
  float quat[4];
  float velocity[3];
  float acceleration[3];
  uint8_t fingers;
  uint8_t touch_reserved[7];
  PadTouch touch[2];
  uint8_t connected;
  uint8_t reserved1[3];
  uint64_t timestamp;
  uint8_t extension[16];
  uint8_t count;
  uint8_t reserved2[15];
};
static_assert(sizeof(PadData) == 0x78, "ScePadData");
static_assert(offsetof(PadData, connected) == 0x4c, "ScePadData.connected");
static_assert(offsetof(PadData, count) == 0x68, "ScePadData.count");

constexpr uint32_t kPadIntercepted = 0x80000000u;
constexpr int kMaxPads = 4;

constexpr uint16_t kSonyVendor = 0x054c;

constexpr bool IsDualShock4(uint16_t vendor, uint16_t product) {
  return vendor == kSonyVendor &&
         (product == 0x05c4 || product == 0x09cc || product == 0x0ba0);
}

constexpr bool IsDualSense(uint16_t vendor, uint16_t product) {
  return vendor == kSonyVendor && (product == 0x0ce6 || product == 0x0df2);
}

inline void NormalizeSample(PadData *pad) {
  if (pad->fingers == 0) {
    pad->touch[0].finger |= 0x80;
    pad->touch[1].finger |= 0x80;
  } else {
    for (PadTouch &touch : pad->touch) {
      if ((touch.finger & 0x80) || touch.y >= 942)
        continue;
      const uint32_t y = (touch.y * 1080u + 471u) / 942u;
      touch.y = static_cast<uint16_t>(y > 1079u ? 1079u : y);
    }
  }
  uint8_t *const axes[4] = {&pad->lx, &pad->ly, &pad->rx, &pad->ry};
  for (uint8_t *axis : axes)
    if (*axis >= 116 && *axis <= 140)
      *axis = 128;
}

inline void NeutralSample(PadData *pad, const PadData &last) {
  memset(pad, 0, sizeof(*pad));
  pad->lx = pad->ly = pad->rx = pad->ry = 128;
  pad->quat[3] = 1.0f;
  pad->connected = 1;
  pad->touch[0].finger = pad->touch[1].finger = 0x80;
  pad->count = last.count;
  pad->timestamp = last.timestamp;
}

constexpr uint64_t kDropGraceMs = 2500;

enum class Feed : uint8_t {
  Sample,
  Neutral,
  None,
};

inline Feed FeedFor(bool connected, uint64_t now_ms, uint64_t *dropped_at_ms) {
  if (connected) {
    *dropped_at_ms = 0;
    return Feed::Sample;
  }
  if (*dropped_at_ms == 0)
    *dropped_at_ms = now_ms ? now_ms : 1;
  return now_ms < *dropped_at_ms || now_ms - *dropped_at_ms < kDropGraceMs
             ? Feed::Neutral
             : Feed::None;
}

constexpr uint16_t kPort = 24454;
constexpr uint32_t kPacketMagic = 0x50345344u;
constexpr uint16_t kPacketVersion = 1;

struct Packet {
  uint32_t magic;
  uint16_t version;
  uint16_t size;
  int32_t user_id;
  uint32_t sequence;
  PadData pad;
};
static_assert(sizeof(Packet) == 16 + sizeof(PadData), "Packet");

inline bool ValidPacket(const void *data, size_t length) {
  if (data == nullptr || length != sizeof(Packet))
    return false;
  Packet head;
  memcpy(&head, data, sizeof(head));
  return head.magic == kPacketMagic && head.version == kPacketVersion &&
         head.size == sizeof(Packet) && head.user_id >= 0 && head.sequence != 0;
}

constexpr uint64_t kSampleLifeUs = 500000;

inline uint32_t ButtonsOf(const void *sample) {
  uint32_t buttons;
  memcpy(&buttons, sample, sizeof(buttons));
  return buttons;
}

inline int32_t AnswerState(int32_t native, void *out, const PadData &sample,
                           bool *translated) {
  *translated = false;
  if (native == 0 && (ButtonsOf(out) & kPadIntercepted))
    return native;
  memcpy(out, &sample, sizeof(sample));
  *translated = true;
  return 0;
}

inline int32_t AnswerQueue(int32_t native, void *out, const PadData &sample,
                           uint32_t sequence, uint32_t *delivered,
                           bool *translated) {
  *translated = false;
  if (native > 0 && (ButtonsOf(out) & kPadIntercepted))
    return native;
  memcpy(out, &sample, sizeof(sample));
  if (sequence == *delivered)
    return 0;
  *delivered = sequence;
  *translated = true;
  return 1;
}

constexpr size_t kExtControllerInfoSize = 48;

inline int32_t AnswerControllerInfo(int32_t native, uint8_t *info,
                                    uint8_t connection_number, bool extended) {
  uint16_t width, height;
  memcpy(&width, info + 4, sizeof(width));
  memcpy(&height, info + 6, sizeof(height));
  if (native != 0 || width == 0 || width > 8192 || height == 0 ||
      height > 8192 || height == 942) {
    const float density = 1.0f;
    const uint16_t size[2] = {1920, 1080};
    memcpy(info, &density, sizeof(density));
    memcpy(info + 4, size, sizeof(size));
    info[8] = info[9] = 13;
    memset(info + 20, 0, 8);
  }
  info[10] = 1;
  info[11] = connection_number;
  const int32_t state[2] = {1, 0};
  memcpy(info + 12, state, sizeof(state));
  if (extended && native != 0) {
    info[28] = 1;
    memset(info + 29, 0, kExtControllerInfoSize - 29);
  }
  return 0;
}

constexpr uint64_t kControlHint = 0x3e0000000ull;
constexpr size_t kControlBytes = 0x10000;
constexpr uint64_t kControlMagic = 0x3147444252345344ull;
constexpr uint32_t kControlLayout = 1;

enum Switch : uint32_t {
  kSwitchOff = 0,
  kSwitchOn = 1,
  kSwitchRetire = 2,
};

enum Status : uint32_t {
  kStatusBridging = 1u << 0,
};

constexpr int kLayerReads = 4;

struct ControlPage {
  uint64_t magic;
  uint32_t layout;
  uint32_t page_size;
  volatile uint32_t wanted;
  volatile uint32_t status;
  uint32_t agent_build;
  volatile uint32_t hook_count;
  volatile int32_t last_error;
  volatile int32_t user_id;
  volatile int32_t handle;
  uint32_t reserved0;
  volatile uint64_t packets;
  volatile uint64_t translated;
  volatile uint64_t intercepted;
  volatile uint64_t info_answers;
  uint64_t read_hooks[kLayerReads];
};
static_assert(sizeof(ControlPage) <= kControlBytes, "ControlPage fits its page");

}
