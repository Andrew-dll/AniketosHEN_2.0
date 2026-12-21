#include "bt_audio/service.hpp"

#include "bt_audio_status.hpp"

extern "C" {
#include "ctl.h"
#include "engine.h"
#include "stop.h"
#include "util.h"
#include "volume.h"
}
#include <aniketos/notify.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <pthread.h>
#include <string>
#include <unistd.h>
#include <vector>

extern "C" {
extern char __start_bta_bss[], __stop_bta_bss[];
extern char __start_bta_data[], __stop_bta_data[];
}

namespace bt_audio {
namespace {

constexpr size_t kMaxDeviceFileBytes = 64 * 1024;
constexpr size_t kMaxFoundDevicesRead = 64;
constexpr size_t kStackSize = 2 * 1024 * 1024;
constexpr int kStopPollUs = 50 * 1000;
constexpr int kRetryPollUs = 100 * 1000;

struct Service {
  std::mutex mutex;
  bool wanted = false;
  int adapter = 0;
  bool thread_alive = false;
  bool live = false;
  std::string failure_toast;
  std::vector<char> data_image;
  bool data_saved = false;
};
Service s_service;
std::atomic<bool> s_stop{false};

void fresh_statics(Service &service) {
  const size_t data_size =
      static_cast<size_t>(__stop_bta_data - __start_bta_data);
  if (!service.data_saved) {
    service.data_image.assign(__start_bta_data, __stop_bta_data);
    service.data_saved = true;
  } else if (data_size != 0) {
    std::memcpy(__start_bta_data, service.data_image.data(), data_size);
  }
  const size_t bss_size =
      static_cast<size_t>(__stop_bta_bss - __start_bta_bss);
  if (bss_size != 0)
    std::memset(__start_bta_bss, 0, bss_size);
}

void *engine_thread(void *) {
  Service &service = s_service;
  int failures = 0;
  for (;;) {
    int run_adapter = 0;
    {
      std::lock_guard<std::mutex> lock(service.mutex);
      if (!service.wanted) {
        service.thread_alive = false;
        return nullptr;
      }
      s_stop.store(false, std::memory_order_release);
      fresh_statics(service);
      run_adapter = service.adapter;
      bta_engine_prepare(run_adapter);
      service.live = true;
    }
    bta_engine_run();
    bool retry_now = s_stop.load(std::memory_order_acquire);
    {
      std::lock_guard<std::mutex> lock(service.mutex);
      service.live = false;
      retry_now = retry_now || service.adapter != run_adapter;
    }
    if (retry_now) {
      failures = 0;
      continue;
    }
    ++failures;
    const int wait_seconds = std::min(5 << std::min(failures - 1, 7), 600);
    for (int i = 0; i < wait_seconds * 10 &&
                    !s_stop.load(std::memory_order_acquire);
         ++i)
      usleep(kRetryPollUs);
  }
}

std::string read_small_file(const char *path) {
  std::string text;
  FILE *file = std::fopen(path, "r");
  if (!file)
    return text;
  char buffer[4096];
  while (text.size() < kMaxDeviceFileBytes) {
    const size_t remaining = kMaxDeviceFileBytes - text.size();
    const size_t chunk = std::min(sizeof(buffer), remaining);
    const size_t got = std::fread(buffer, 1, chunk, file);
    if (got == 0)
      break;
    text.append(buffer, got);
  }
  std::fclose(file);
  return text;
}

}

void apply(bool enabled, int adapter) {
  Service &service = s_service;
  std::lock_guard<std::mutex> lock(service.mutex);
  if (adapter != 1 && adapter != 2)
    adapter = 0;
  const bool adapter_changed = adapter != service.adapter;
  service.adapter = adapter;
  const bool was_wanted = service.wanted;
  service.wanted = enabled;
  if (!enabled) {
    if (was_wanted)
      s_stop.store(true, std::memory_order_release);
    return;
  }
  if (!was_wanted)
    service.failure_toast.clear();
  if (service.live && adapter_changed)
    (void)bta_engine_set_adapter(adapter);
  if (adapter_changed && !service.live)
    s_stop.store(true, std::memory_order_release);
  if (service.thread_alive)
    return;
  service.thread_alive = true;
  pthread_attr_t attr;
  pthread_attr_init(&attr);
  pthread_attr_setstacksize(&attr, kStackSize);
  pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
  pthread_t thread{};
  const int created = pthread_create(&thread, &attr, engine_thread, nullptr);
  pthread_attr_destroy(&attr);
  if (created != 0)
    service.thread_alive = false;
}

std::string status_json() {
  Service &service = s_service;
  bt_audio_status::Status status;
  std::string saved_path, found_path;
  {
    std::lock_guard<std::mutex> lock(service.mutex);
    status.running = service.live;
    if (service.live) {
      CTL_LOCK(&bta_shared);
      status.state = bta_shared.state;
      status.detail = bta_shared.detail;
      status.device = bta_shared.device;
      status.codec = bta_shared.codec;
      status.battery = bta_shared.batt_pct;
      status.usb_adapter = bta_shared.bt_external != 0;
      if (status.state == "streaming")
        status.volume = bta_volume_now(
            bta_volume_mode(bta_shared.avrcp, bta_shared.frames),
            bta_shared.hs_volume, bta_shared.gain_pct);
      saved_path = bta_shared.saved_path;
      found_path = bta_shared.devices_path;
      bta_shared.page_seen_ms = now_ms();
      bta_shared.status_polls++;
      CTL_UNLOCK(&bta_shared);
    }
  }
  if (!status.running)
    status.state = "off";
  if (!saved_path.empty())
    status.saved = bt_audio_status::devices_from(
        read_small_file(saved_path.c_str()), bt_audio_status::kMaxSaved);
  if (!found_path.empty()) {
    for (bt_audio_status::Device &device : bt_audio_status::devices_from(
             read_small_file(found_path.c_str()), kMaxFoundDevicesRead)) {
      const bool saved = std::any_of(
          status.saved.begin(), status.saved.end(),
          [&device](const bt_audio_status::Device &known) {
            return known.address == device.address;
          });
      if (!saved)
        status.found.push_back(std::move(device));
    }
  }
  return bt_audio_status::pack(status);
}

bool command(const std::string &name, const std::string &argument) {
  Service &service = s_service;
  if (name == "stop") {
    shutdown(bt_audio_status::kUnloadWaitMs);
    return true;
  }
  std::lock_guard<std::mutex> lock(service.mutex);
  if (!service.live)
    return false;
  if (name == "scan")
    return bta_engine_scan() != 0;
  if (name == "disconnect")
    return bta_engine_disconnect() != 0;
  if (name == "reconnect")
    return bta_engine_reconnect() != 0;
  if (name == "volume") {
    const int percent = bt_audio_status::volume_from_text(argument);
    return percent >= 0 && bta_engine_set_volume(percent) != 0;
  }
  if (!bt_audio_status::address_ok(argument))
    return false;
  if (name == "connect")
    return bta_engine_connect(argument.c_str()) != 0;
  if (name == "forget")
    return bta_engine_forget(argument.c_str()) != 0;
  return false;
}

void shutdown(int wait_ms) {
  Service &service = s_service;
  {
    std::lock_guard<std::mutex> lock(service.mutex);
    if (!service.thread_alive)
      return;
    service.wanted = false;
    s_stop.store(true, std::memory_order_release);
  }
  for (int waited = 0; waited < wait_ms; waited += 50) {
    {
      std::lock_guard<std::mutex> lock(service.mutex);
      if (!service.thread_alive)
        return;
    }
    usleep(kStopPollUs);
  }
}

}

extern "C" int bta_stop_requested(void) {
  return bt_audio::s_stop.load(std::memory_order_acquire) ? 1 : 0;
}

extern "C" void bta_notify(const char *key, const char *text) {
  if (std::strstr(key, "adapter")) {
    std::lock_guard<std::mutex> lock(bt_audio::s_service.mutex);
    if (bt_audio::s_service.failure_toast == key)
      return;
    bt_audio::s_service.failure_toast = key;
  }
  aniketos_notify(true, key, text ? text : "");
}
