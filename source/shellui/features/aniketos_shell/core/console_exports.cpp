#include "aniketos_shell/core/console_exports.hpp"

#include "aniketos_shell/hardware/power_indicator.hpp"
#include "aniketos_shell/hardware/shell_buzzer.hpp"
#include "defs.h"
#include "ps5/kernel.h"
#include "x5guard/diag.hpp"
extern "C" {
#include <aniketos/proc.h>
}

int (*sceKernelGetHwModelName)(char *name) = nullptr;
int (*sceKernelGetHwSerialNumber)(char *serial) = nullptr;
long (*sceKernelGetCpuFrequency)(void) = nullptr;
int (*sceShellCoreUtilGetFreeSizeOfUserPartition)(
    uint64_t *free_bytes, uint64_t *total_bytes) = nullptr;
int (*sceShellCoreUtilGetEffectiveTotalSizeOfUserPartition)(
    uint64_t *total_bytes) = nullptr;

namespace {

void *sceKernelIccSetBuzzer = nullptr;
void *sceKernelIccSetBuzzerDimSetting = nullptr;
void *sceKernelIccIndicatorBootDone = nullptr;
void *sceKernelIccIndicatorStandby = nullptr;
void *sceKernelIccIndicatorStandbyBoot = nullptr;
void *sceKernelIccNotifyBootStatus = nullptr;
void *sceKernelIccSetDynamicLedDimSetting = nullptr;

}

namespace ConsoleExports {

void Resolve(pid_t pid) {
  X5Guard::Diag::Scope scope("ConsoleExports");
  int libkernel = get_module_handle(pid, "libkernel.sprx");
  if (libkernel <= 0)
    libkernel = libSceKernelHandle;

  KERNEL_DLSYM(libkernel, sceKernelIccSetBuzzer);
  KERNEL_DLSYM(libkernel, sceKernelIccSetBuzzerDimSetting);
  KERNEL_DLSYM(libkernel, sceKernelIccIndicatorBootDone);
  KERNEL_DLSYM(libkernel, sceKernelIccIndicatorStandby);
  KERNEL_DLSYM(libkernel, sceKernelIccIndicatorStandbyBoot);
  KERNEL_DLSYM(libkernel, sceKernelIccNotifyBootStatus);
  KERNEL_DLSYM(libkernel, sceKernelIccSetDynamicLedDimSetting);
  const struct {
    const char *name;
    const void *address;
  } resolved[] = {
      {"sceKernelIccSetBuzzer", sceKernelIccSetBuzzer},
      {"sceKernelIccSetBuzzerDimSetting", sceKernelIccSetBuzzerDimSetting},
      {"sceKernelIccIndicatorBootDone", sceKernelIccIndicatorBootDone},
      {"sceKernelIccIndicatorStandby", sceKernelIccIndicatorStandby},
      {"sceKernelIccIndicatorStandbyBoot", sceKernelIccIndicatorStandbyBoot},
      {"sceKernelIccNotifyBootStatus", sceKernelIccNotifyBootStatus},
      {"sceKernelIccSetDynamicLedDimSetting",
       sceKernelIccSetDynamicLedDimSetting},
  };
  for (const auto &symbol : resolved)
    X5Guard::Diag::Note(X5Guard::Diag::Kind::Symbol, symbol.name,
                        symbol.address != nullptr, "libkernel");

  AniketosShell::Buzzer::Configure(sceKernelIccSetBuzzer,
                                   sceKernelIccSetBuzzerDimSetting);
  AniketosShell::PowerIndicator::Configure(
      sceKernelIccIndicatorBootDone, sceKernelIccIndicatorStandby,
      sceKernelIccIndicatorStandbyBoot, sceKernelIccSetDynamicLedDimSetting,
      sceKernelIccNotifyBootStatus);
}

void LogResolved() {}

}
