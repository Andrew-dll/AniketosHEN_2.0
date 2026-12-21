/* SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Portions ported from PoorDS4 0.2.0
 * (https://github.com/ItsBlurf/PoorDS4, by ItsBlurf, GPL-3.0-or-later;
 * payload/wireless_ds4.c, source_device_discovery.h,
 * game_pad_bridge_main.c), which builds on Ghostcontrol by StonedModder.
 */
#include "aniketos_shell/controller/ds4_source.hpp"

#include "aniketos_shell/input/pad_reader.hpp"
#include "aniketos_ui/monotonic_clock.hpp"
#include "external_symbols.hpp"
#include "hooked_funcs.hpp"
#include "shellui_types.hpp"

#include <aniketos/ds4_bridge.hpp>
#include <ps5/kernel.h>

#include <arpa/inet.h>
#include <atomic>
#include <cstring>
#include <netinet/in.h>
#include <pthread.h>
#include <sys/socket.h>
#include <unistd.h>

extern "C" {
int scePadOpen(int user_id, int type, int index, const void *param);
int scePadClose(int handle);
int scePadReadState(int handle, void *data);
int scePadGetHandle(int user_id, int type, int index);
int scePadGetDeviceId(int handle, void *device_id);
int sceUserServiceGetLoginUserIdList(int32_t users[4]);
}

namespace Ds4Source {
namespace {

using namespace aniketos::ds4;
using AniketosUI::MonotonicMs;
using AniketosUI::SleepMs;

constexpr long kSampleMs = 4;
constexpr long kIdleMs = 250;
constexpr uint64_t kSurveyMs = 1000;

std::atomic<bool> s_running{false};
std::atomic<bool> s_stop{false};

int (*s_device_info)(int device_id, void *info) = nullptr;
int (*s_is_ds4)(int handle) = nullptr;

void resolve() {
  static bool resolved = false;
  if (resolved)
    return;
  resolved = true;
  uint32_t pad = 0;
  if (kernel_dynlib_handle(getpid(), "libScePad.sprx", &pad) != 0 || !pad)
    return;
  s_device_info = reinterpret_cast<decltype(s_device_info)>(
      kernel_dynlib_dlsym(getpid(), pad, "scePadGetDeviceInfo"));
  s_is_ds4 = reinterpret_cast<decltype(s_is_ds4)>(
      kernel_dynlib_dlsym(getpid(), pad, "scePadIsDS4Connected"));
}

struct Pad {
  int user = -1;
  int handle = -1;
  bool owned = false;
  bool ds4 = false;
  uint32_t sequence = 0;
  uint64_t dropped_at_ms = 0;
  PadData last{};
};

void release(Pad &pad) {
  if (pad.handle >= 0 && pad.owned)
    (void)scePadClose(pad.handle);
  pad.handle = -1;
  pad.owned = false;
}

bool is_dualshock4(const Pad &pad) {
  int32_t device = -1;
  uint8_t info[256] = {};
  if (s_device_info && scePadGetDeviceId(pad.handle, &device) == 0 &&
      device >= 0 && s_device_info(device, info) == 0) {
    uint16_t vendor = 0;
    uint16_t product = 0;
    memcpy(&vendor, info + 16, sizeof(vendor));
    memcpy(&product, info + 18, sizeof(product));
    if (vendor || product)
      return IsDualShock4(vendor, product);
  }
  return s_is_ds4 && s_is_ds4(pad.handle) > 0;
}

void survey(Pad (&pads)[kMaxPads]) {
  int32_t users[kMaxPads] = {-1, -1, -1, -1};
  if (sceUserServiceGetLoginUserIdList(users) != 0) {
    for (int32_t &user : users)
      user = -1;
  }
  int front = -1;
  (void)sceUserServiceGetForegroundUser(&front);
  const bool reader_waits = AniketosShell::Input::ActivePadHandle() < 0;
  for (int i = 0; i < kMaxPads; ++i) {
    Pad &pad = pads[i];
    if (pad.user != users[i] ||
        (pad.owned && pad.user == front && reader_waits)) {
      release(pad);
      const int user = users[i];
      pad = Pad{};
      pad.user = user;
    }
    if (pad.user < 0)
      continue;
    if (pad.handle < 0) {
      pad.handle = scePadGetHandle(pad.user, 0, 0);
      if (pad.handle < 0 && !(pad.user == front && reader_waits)) {
        pad.handle = scePadOpen(pad.user, 0, 0, nullptr);
        pad.owned = pad.handle >= 0;
      }
      if (pad.handle < 0)
        continue;
    }
    const bool ds4 = is_dualshock4(pad);
    if (ds4 != pad.ds4)
      pad.ds4 = ds4;
  }
}

bool send_sample(Pad &pad, int fd, const sockaddr_in &to, uint64_t now_ms) {
  PadData data{};
  if (scePadReadState(pad.handle, &data) != 0) {
    release(pad);
    return false;
  }
  Packet packet{};
  const Feed feed = FeedFor(data.connected != 0, now_ms, &pad.dropped_at_ms);
  switch (feed) {
  case Feed::None:
    return false;
  case Feed::Neutral:
    NeutralSample(&packet.pad, pad.last);
    break;
  case Feed::Sample:
    NormalizeSample(&data);
    pad.last = packet.pad = data;
    break;
  }
  packet.magic = kPacketMagic;
  packet.version = kPacketVersion;
  packet.size = sizeof(packet);
  packet.user_id = pad.user;
  if (++pad.sequence == 0)
    ++pad.sequence;
  packet.sequence = pad.sequence;
  if (sendto(fd, &packet, sizeof(packet), 0,
             reinterpret_cast<const sockaddr *>(&to), sizeof(to)) < 0)
    return false;
  return true;
}

void *thread_main(void *) {
  resolve();
  sockaddr_in to{};
  to.sin_len = sizeof(to);
  to.sin_family = AF_INET;
  to.sin_port = htons(kPort);
  to.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  int fd = -1;
  Pad pads[kMaxPads];
  bool game = false;
  uint64_t survey_at = 0;
  while (!s_stop.load(std::memory_order_acquire)) {
    const uint64_t now = MonotonicMs();
    if (now >= survey_at) {
      survey_at = now + kSurveyMs;
      game = sceSystemServiceGetAppIdOfRunningBigApp &&
             sceSystemServiceGetAppIdOfRunningBigApp() >= 0;
      survey(pads);
    }
    bool sent = false;
    if (game) {
      if (fd < 0)
        fd = socket(AF_INET, SOCK_DGRAM, 0);
      for (Pad &pad : pads) {
        if (fd >= 0 && pad.ds4 && pad.handle >= 0 &&
            send_sample(pad, fd, to, now))
          sent = true;
      }
    }
    SleepMs(sent ? kSampleMs : kIdleMs);
  }
  for (Pad &pad : pads)
    release(pad);
  if (fd >= 0)
    close(fd);
  s_running.store(false, std::memory_order_release);
  return nullptr;
}

}

void Tick() {
  if (!g_settings.ds4_in_ps5_games) {
    s_stop.store(true, std::memory_order_relaxed);
    return;
  }
  static uint64_t retry_at = 0;
  if (MonotonicMs() < retry_at ||
      s_running.exchange(true, std::memory_order_acq_rel))
    return;
  s_stop.store(false, std::memory_order_relaxed);
  pthread_t thread{};
  if (pthread_create(&thread, nullptr, thread_main, nullptr) != 0) {
    s_running.store(false, std::memory_order_release);
    retry_at = MonotonicMs() + 5000;
    return;
  }
  pthread_detach(thread);
}

}
