#include "aniketos_shell/hardware/shell_buzzer.hpp"

#include "x5guard/diag.hpp"

namespace AniketosShell::Buzzer {
namespace {

using SetBuzzerFn = int (*)(int);
using SetDimSettingFn = int (*)(int);

SetBuzzerFn s_set_buzzer = nullptr;
SetDimSettingFn s_set_dim_setting = nullptr;

}

void Configure(void *set_buzzer, void *set_dim_setting) {
  s_set_buzzer = reinterpret_cast<SetBuzzerFn>(set_buzzer);
  s_set_dim_setting = reinterpret_cast<SetDimSettingFn>(set_dim_setting);
  namespace Diag = X5Guard::Diag;
  Diag::Scope scope("Buzzer");
  Diag::Note(Diag::Kind::Symbol, "libkernel:sceKernelIccSetBuzzer",
             s_set_buzzer != nullptr);
  Diag::Note(Diag::Kind::Symbol, "libkernel:sceKernelIccSetBuzzerDimSetting",
             s_set_dim_setting != nullptr);
  if (!s_set_buzzer) {
    Diag::FeatureOff("Buzzer",
                     "sceKernelIccSetBuzzer not exported by libkernel");
  }
}

bool PlayTest(Pattern pattern) {
  return s_set_buzzer &&
         s_set_buzzer(static_cast<int>(pattern)) == 0;
}

bool SetVolume(Volume volume) {
  return s_set_dim_setting &&
         s_set_dim_setting(static_cast<int>(volume)) == 0;
}

bool SetVolumeAndConfirm(Volume volume) {
  if (!SetVolume(volume) || !s_set_buzzer)
    return false;
  return s_set_buzzer(static_cast<int>(Pattern::Short)) == 0;
}

}
