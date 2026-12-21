#include "aniketos_shell/hardware/power_indicator.hpp"

#include "x5guard/diag.hpp"
#include <time.h>

namespace AniketosShell::PowerIndicator {
namespace {

using IndicatorFn = unsigned long long (*)();
using SetBrightnessFn = int (*)(int);
using NotifyBootStatusFn = int (*)(int);

constexpr int kRestContextSteps = 64;
constexpr int kNormalContextResets = 3;
constexpr long kContextStepNs = 60 * 1000 * 1000;

IndicatorFn s_boot_done = nullptr;
IndicatorFn s_standby = nullptr;
IndicatorFn s_standby_boot = nullptr;
SetBrightnessFn s_set_brightness = nullptr;
NotifyBootStatusFn s_notify_boot_status = nullptr;
Color s_last_color = Color::White;
bool s_orange_context_ready = false;

bool enter_orange_context() {
  if (s_orange_context_ready)
    return true;
  if (!s_notify_boot_status)
    return false;

  const timespec delay{0, kContextStepNs};
  for (int status = 0; status < kRestContextSteps; ++status) {
    (void)s_notify_boot_status(status);
    (void)nanosleep(&delay, nullptr);
  }
  s_orange_context_ready = true;
  return true;
}

void leave_orange_context() {
  if (!s_notify_boot_status)
    return;
  const timespec delay{0, kContextStepNs};
  for (int i = 0; i < kNormalContextResets; ++i) {
    (void)s_notify_boot_status(0);
    (void)nanosleep(&delay, nullptr);
  }
  s_orange_context_ready = false;
}

IndicatorFn preset_of(Color color) {
  switch (color) {
  case Color::White:
    return s_boot_done;
  case Color::Blue:
    return s_standby_boot;
  case Color::Orange:
    return s_standby;
  }
  return nullptr;
}

}

void Configure(void *boot_done, void *standby, void *standby_boot,
               void *set_dynamic_led_dim_setting, void *notify_boot_status) {
  s_boot_done = reinterpret_cast<IndicatorFn>(boot_done);
  s_standby = reinterpret_cast<IndicatorFn>(standby);
  s_standby_boot = reinterpret_cast<IndicatorFn>(standby_boot);
  s_set_brightness =
      reinterpret_cast<SetBrightnessFn>(set_dynamic_led_dim_setting);
  s_notify_boot_status =
      reinterpret_cast<NotifyBootStatusFn>(notify_boot_status);
  s_orange_context_ready = false;
  namespace Diag = X5Guard::Diag;
  Diag::Scope scope("PowerIndicator");
  Diag::Note(Diag::Kind::Symbol, "libkernel:sceKernelIccIndicatorBootDone",
             s_boot_done != nullptr);
  Diag::Note(Diag::Kind::Symbol, "libkernel:sceKernelIccIndicatorStandby",
             s_standby != nullptr);
  Diag::Note(Diag::Kind::Symbol, "libkernel:sceKernelIccIndicatorStandbyBoot",
             s_standby_boot != nullptr);
  Diag::Note(Diag::Kind::Symbol,
             "libkernel:sceKernelIccSetDynamicLedDimSetting",
             s_set_brightness != nullptr);
  Diag::Note(Diag::Kind::Symbol, "libkernel:sceKernelIccNotifyBootStatus",
             s_notify_boot_status != nullptr);
  if (!s_boot_done && !s_standby && !s_standby_boot)
    Diag::FeatureOff("PowerIndicator",
                     "no sceKernelIccIndicator* preset exported by libkernel");
}

bool SetColor(Color color) {
  const IndicatorFn preset = preset_of(color);
  if (!preset)
    return false;
  if (color != Color::Orange && s_last_color == Color::Orange)
    leave_orange_context();
  if (color == Color::Orange)
    (void)enter_orange_context();
  (void)preset();
  s_last_color = color;
  return true;
}

void RestoreNormal() { (void)SetColor(Color::White); }

}
