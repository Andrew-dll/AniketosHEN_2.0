/* Copyright (C) 2025 OnionHEN / LightningMods */

#include "startup_navigation.hpp"
#include <aniketos/settings.hpp>
#include <ps5/kernel.h>

#include <cstddef>
#include <cstdint>

extern "C" {
int sceKernelLoadStartModule(const char *name, size_t argc, const void *argv,
                             uint32_t flags, uint32_t option, int *result);
int sceUserServiceGetForegroundUser(int *user_id);
}

namespace aniketos::daemon {
namespace {

constexpr char kShellUiUtilModule[] =
    "/system_ex/common_ex/lib/libSceShellUIUtil.sprx";
constexpr char kHomeMenuUri[] =
    "pshomeui:navigateToHome?bootCondition=psButton";

struct ShellUiLaunchByUriParams {
  unsigned int size;
  uint32_t user_id;
};

void navigate_home_menu_via_uri() {
  using ShellUiUtilInitialize = int (*)();
  using ShellUiUtilLaunchByUri =
      int (*)(const char *, ShellUiLaunchByUriParams *);

  const int module_handle = sceKernelLoadStartModule(
      kShellUiUtilModule, 0, nullptr, 0, 0, nullptr);
  if (module_handle < 0)
    return;

  const auto initialize = reinterpret_cast<ShellUiUtilInitialize>(
      kernel_dynlib_dlsym(-1, static_cast<uint32_t>(module_handle),
                          "sceShellUIUtilInitialize"));
  const auto launch_by_uri = reinterpret_cast<ShellUiUtilLaunchByUri>(
      kernel_dynlib_dlsym(-1, static_cast<uint32_t>(module_handle),
                          "sceShellUIUtilLaunchByUri"));
  if (!initialize || !launch_by_uri)
    return;

  ShellUiLaunchByUriParams params{};
  params.size = sizeof(params);
  (void)initialize();

  int user_id = 0;
  (void)sceUserServiceGetForegroundUser(&user_id);
  params.user_id = static_cast<uint32_t>(user_id);

  (void)launch_by_uri(kHomeMenuUri, &params);
}

}

void apply_startup_destination(const Settings &settings) {
  if (settings.startup_open_after_load != kStartupOpenHomeMenu)
    return;
  navigate_home_menu_via_uri();
}

}
