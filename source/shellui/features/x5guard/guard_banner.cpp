#include "x5guard/guard_banner.hpp"

#include "aniketos_ui/mono_reflect.hpp"
#include "hooked_funcs.hpp"
#include "x5guard/diag.hpp"

#include <aniketos/ipc_server.hpp>
#include <atomic>
#include <cstdint>
#include <ps5/kernel.h>
#include <string>
#include <unistd.h>

namespace X5Guard {

namespace {

namespace Reflect = AniketosUI::Reflect;

using SendById = int (*)(int user_id, bool is_logged, const char *use_case,
                         const char *params);

constexpr const char *kUseCase = "PERSISTENT_BANNER_DEBUG";
constexpr int kEveryone = 0xFE;
constexpr const char *kItemType = "RemotePlay";
constexpr int kDurationMs = 4000;

SendById ResolveSend() {
  Diag::Scope scope("GuardBanner");
  uint32_t module = 0;
  if (kernel_dynlib_handle(getpid(), "libSceNotification.sprx", &module) != 0) {
    uint32_t kernel = 0;
    const bool kernel_found =
        kernel_dynlib_handle(getpid(), "libkernel_sys.sprx", &kernel) == 0 ||
        kernel_dynlib_handle(getpid(), "libkernel.sprx", &kernel) == 0;
    if (!Diag::Note(Diag::Kind::Symbol, "libkernel_sys|libkernel:handle",
                    kernel_found, "neither module handle found")) {
      Diag::FeatureOff("GuardBanner", "libkernel handle not found");
      return nullptr;
    }
    const intptr_t load_address =
        kernel_dynlib_dlsym(-1, kernel, "sceKernelLoadStartModule");
    if (!Diag::Note(Diag::Kind::Symbol,
                    "libkernel:sceKernelLoadStartModule", load_address > 0)) {
      Diag::FeatureOff("GuardBanner", "sceKernelLoadStartModule unresolved");
      return nullptr;
    }
    const auto load = reinterpret_cast<int (*)(
        const char *, size_t, const void *, uint32_t, void *, int *)>(
        load_address);
    const int loaded = load("/system/common/lib/libSceNotification.sprx", 0,
                            nullptr, 0, nullptr, nullptr);
    if (!Diag::Note(Diag::Kind::Symbol, "libSceNotification.sprx:load",
                    loaded > 0,
                    "not loaded; LoadStartModule=" + std::to_string(loaded))) {
      Diag::FeatureOff("GuardBanner", "libSceNotification.sprx did not load (" +
                                          std::to_string(loaded) + ")");
      return nullptr;
    }
    module = static_cast<uint32_t>(loaded);
  }
  const intptr_t address =
      kernel_dynlib_dlsym(-1, module, "sceNotificationSendById");
  if (!Diag::Note(Diag::Kind::Symbol, "libSceNotification:sceNotificationSendById",
                  address > 0)) {
    Diag::FeatureOff("GuardBanner", "sceNotificationSendById unresolved");
    return nullptr;
  }
  return reinterpret_cast<SendById>(address);
}

SendById Sender() {
  static const SendById send = ResolveSend();
  return send;
}

}

std::string BannerPrefix() {
  return "\xE2\x9A\xA0\xEF\xB8\x8E x5Guard\xE2\x84\xA2";
}

void PrepareBanner() { (void)Sender(); }

bool ShowBanner(const std::string &text) {
  const SendById send = Sender();
  if (!send)
    return false;
  const std::string params =
      std::string("{\"itemType\":\"") + kItemType +
      "\",\"template\":\"PersistentToast\",\"eventType\":\"begin\","
      "\"priority\":\"High\",\"duration\":" +
      std::to_string(kDurationMs) + ",\"viewData\":{\"text\":\"" +
      aniketos::ipc_json_escape(text) + "\"}}";
  return send(kEveryone, false, kUseCase, params.c_str()) == 0;
}

namespace {
std::atomic<bool> s_sound_due{false};
}

void QueueAlertSound() { s_sound_due.store(true, std::memory_order_release); }

void PlayPendingAlertSound() {
  if (!s_sound_due.exchange(false, std::memory_order_acq_rel))
    return;
  static bool resolved = false;
  static MonoMethod *instance = nullptr;
  static MonoMethod *play = nullptr;
  static int32_t sound = -1;
  if (!resolved) {
    resolved = true;
    Diag::Scope scope("GuardBanner");
    MonoImage *pui = getDLLimage("Sce.PlayStation.PUI.dll");
    MonoClass *app = pui ? mono_class_from_name(pui, "Sce.PlayStation.PUI",
                                                "Application")
                         : nullptr;
    MonoClass *type = pui ? mono_class_from_name(pui, "Sce.PlayStation.PUI",
                                                 "SystemSoundType")
                          : nullptr;
    instance = Reflect::MethodOf(app, "get_Instance", 0);
    {
      Diag::Probe probe;
      play = Reflect::MethodOf(app, "PlaySystemSound", 2);
    }
    if (!play) {
      play = Reflect::MethodOf(app, "PlaySystemSound", 1);
      if (play && !Reflect::HasSignature(
                      play, {"Sce.PlayStation.PUI.SystemSoundType"}))
        play = nullptr;
    }
    if (!type ||
        !Reflect::EnumValue(type, "DisabledWidgetPressed", &sound))
      sound = -1;
  }
  if (!instance || !play || sound < 0)
    return;
  MonoObject *exception = nullptr;
  MonoObject *app = mono_runtime_invoke(instance, nullptr, nullptr, &exception);
  if (exception || !app)
    return;
  void *arguments[2] = {&sound, nullptr};
  mono_runtime_invoke(play, app, arguments, &exception);
}

}
