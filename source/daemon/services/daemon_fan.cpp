/* Copyright (C) 2026 OnionHEN / LightningMods */

#include "daemon_ops.hpp"
#include "globalconf.hpp"
#include <aniketos/notify.h>
#include <aniketos/settings.hpp>

#include <atomic>
#include <cerrno>
#include <fcntl.h>
#include <mutex>
#include <sys/ioctl.h>
#include <unistd.h>

namespace {

constexpr unsigned long kFanIoctl = 0xC01C8F07UL;
constexpr unsigned long kFanGetIoctl = 0xC01C8F08UL;
constexpr unsigned int kFanRewriteSeconds = 2;
constexpr int kFanProfileBytes = 28;
constexpr int kFanThresholdOffset = 5;

enum class FanWriteResult {
  Ok,
  OpenFailed,
  IoctlFailed,
};

std::mutex fan_mutex;
std::atomic<int> stock_fan_target{0};

bool valid_fan_target(int temp) {
  return temp >= aniketos::kFanThresholdMinCelsius &&
         temp <= aniketos::kFanThresholdMaxCelsius;
}

FanWriteResult write_icc_fan_threshold(int temp) {
  temp = aniketos::clamp_fan_threshold(temp);

  std::lock_guard<std::mutex> lock(fan_mutex);
  const int fd = open("/dev/icc_fan", O_RDWR);
  if (fd < 0)
    return FanWriteResult::OpenFailed;

  char profile[kFanProfileBytes] = {};
  int rc = ioctl(fd, kFanGetIoctl, profile);
  if (rc >= 0) {
    const int current = static_cast<unsigned char>(
        profile[kFanThresholdOffset]);
    if (valid_fan_target(current) && stock_fan_target.load(
                                         std::memory_order_relaxed) == 0)
      stock_fan_target.store(current, std::memory_order_relaxed);
    if (current == temp) {
      close(fd);
      return FanWriteResult::Ok;
    }
    profile[kFanThresholdOffset] = static_cast<char>(temp);
    rc = ioctl(fd, kFanIoctl, profile);
    if (rc >= 0) {
      char verified[kFanProfileBytes] = {};
      rc = ioctl(fd, kFanGetIoctl, verified);
      if (rc >= 0 &&
          static_cast<unsigned char>(verified[kFanThresholdOffset]) != temp) {
        errno = EIO;
        rc = -1;
      }
    }
  }
  const int ioctl_errno = errno;
  close(fd);
  if (rc < 0) {
    errno = ioctl_errno;
    return FanWriteResult::IoctlFailed;
  }
  return FanWriteResult::Ok;
}

}

bool set_fan_threshold(int temp) {
  switch (write_icc_fan_threshold(temp)) {
  case FanWriteResult::Ok:
    return true;
  case FanWriteResult::OpenFailed:
    aniketos_notify(true, "notify.fan.open_failed");
    break;
  case FanWriteResult::IoctlFailed:
    aniketos_notify(true, "notify.fan.set_failed");
    break;
  }
  return false;
}

bool restore_automatic_fan() {
  const int stock = stock_fan_target.load(std::memory_order_relaxed);
  return set_fan_threshold(valid_fan_target(stock)
                               ? stock
                               : aniketos::kFanAutomaticThresholdCelsius);
}

void *fan_maintenance_thread(void *) noexcept {
  while (!g_stack_shutting_down.load(std::memory_order_acquire)) {
    const aniketos::Settings settings = g_settings.snapshot();
    if (settings.enable_fan_speed)
      (void)write_icc_fan_threshold(settings.fan_threshold);
    sleep(kFanRewriteSeconds);
  }
  return nullptr;
}
