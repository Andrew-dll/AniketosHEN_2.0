/* Copyright (C) 2025 OnionHEN / LightningMods

This program is free software; you can redistribute it and/or modify it
under the terms of the GNU General Public License as published by the
Free Software Foundation; either version 3, or (at your option) any
later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program; see the file COPYING. If not, see
<http://www.gnu.org/licenses/>.  */

#include "aniketos_shell/core/embedded_assets.hpp"
#include "detour.h"
#include "homeui_top_nav_patch.hpp"
#include "hooked_funcs.hpp"
#include "settings_bundle_patch.hpp"
#include "toolbox_i18n.hpp"
#include "x5guard/diag.hpp"
#include "x5guard/dumper.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <unistd.h>

int (*oOnPress)(MonoObject *Instance, MonoObject *element, MonoObject *e) =
    nullptr;
int (*oOnPreCreate)(MonoObject *Instance, MonoObject *element) = nullptr;
MonoString *(*CxmlUri)(MonoObject *obj, MonoString *uri) = nullptr;
uint64_t (*GetManifestResourceStream_Original)(uint64_t inst,
                                               MonoString *FileName) = nullptr;
void (*DebugSettings_GetModel_Orig)(MonoObject *instance, MonoObject *param,
                                    MonoObject *promise) = nullptr;
GamePadData (*GetData)(int deviceIndex) = nullptr;

bool (*boot_orig)(MonoString *uri, int opt,
                  MonoString *titleIdForBootAction) = nullptr;
void (*OnShareButton_orig)(MonoObject *data) = nullptr;
bool (*boot_orig_2)(MonoString *uri, int opt) = nullptr;

void (*CaptureScreen_orig_old)(MonoObject *inst, int userId, long deviceId,
                               int capType, MonoObject *capacityInfo) = nullptr;
void (*CaptureScreen_orig_new)(MonoObject *inst, int userId, long deviceId,
                               int capType, MonoString *format,
                               MonoObject *capacityInfo) = nullptr;
void (*createJson)(MonoObject *, MonoObject *array, MonoString *id,
                   MonoString *label, MonoString *actionUrl,
                   MonoString *actionId, MonoString *messageId,
                   MonoObject *subMenu, bool enable) = nullptr;

int (*__sys_regmgr_call)(long, long, int *, int *, long) = nullptr;

MonoString *(*oGetString)(MonoObject *Instance, MonoString *str) = nullptr;
int (*LaunchApp_orig)(MonoString *titleId, uint64_t *args, int argsSize,
                      LaunchAppParam *param) = nullptr;

MonoClass *MemoryStream_IO = nullptr;
MonoObject *MemoryStream_Instance = nullptr;
MonoMethod *set_value_method = nullptr;

static MonoString *create_ui_string(const char *utf8) {
  if (!utf8 || !mono_string_new)
    return nullptr;
  MonoDomain *domain = mono_domain_get ? mono_domain_get() : nullptr;
  if (!domain)
    domain = Root_Domain;
  if (!domain)
    return nullptr;
  return mono_string_new(domain, utf8);
}

struct StringTranslation {
  const char *resource_name;
  const char *translation_key;
};

static constexpr StringTranslation kStringTranslations[] = {
    {"msg_options", "pkg.msg.options"},
    {"msg_installing", "pkg.msg.installing"},
    {"msg_yes", "pkg.msg.yes"},
    {"msg_no", "pkg.msg.no"},
    {"msg_sort", "pkg.msg.sort"},
    {"msg_sort_name_az", "pkg.msg.sort_az"},
    {"msg_sort_name_za", "pkg.msg.sort_za"},
    {"msg_updated", "pkg.msg.updated"},
    {"msg_wait", "pkg.msg.wait"},
    {"msg_ok", "pkg.msg.ok"},
    {"msg_cancel_vb", "pkg.msg.cancel"},
    {"msg_select_all", "pkg.msg.select_all"},
};

MonoString *GetString_Hook(MonoObject *Instance, MonoString *str) {
  if (!shellui_hooks_are_ready())
    return oGetString ? oGetString(Instance, str) : str;

  if (!str || !Instance) {
    if (oGetString)
      return oGetString(Instance, str);
    return str;
  }

  const std::string resource_name = Mono_to_String(str);
  for (const auto &entry : kStringTranslations) {
    if (resource_name == entry.resource_name)
      return create_ui_string(toolbox_i18n::tr(entry.translation_key));
  }

  if (resource_name.rfind("msg_", 0) != 0)
    return str;

  if (!oGetString)
    return str;
  return oGetString(Instance, str);
}

int ioctl_hook(int fd, unsigned long request, void *argp) {
  constexpr int kIoctlSyscall = 0x36;
  constexpr unsigned long kDecryptRnpsBundle = 0xC0105203;

  const int ret = __syscall(kIoctlSyscall, fd, request, argp);
  if (shellui_hooks_are_ready() && ret == 0 && request == kDecryptRnpsBundle) {
    auto *args = static_cast<ioctl_C0105203_args *>(argp);
    if (!args || !args->buffer || args->size <= 0)
      return ret;

    auto *buffer = static_cast<unsigned char *>(args->buffer);
    X5Guard::Dumper::OnDecrypted(buffer, static_cast<size_t>(args->size));
    patch_settings_bundle(buffer, args->size);
    patch_homeui_top_nav(buffer, &args->size, args->size);
  }
  return ret;
}

MonoString *CxmlUri_Hook(MonoObject *Instance, MonoString *uri) {
  if (!shellui_hooks_are_ready())
    return CxmlUri ? CxmlUri(Instance, uri) : uri;

  if (!Instance || !uri)
    return CxmlUri(Instance, uri);

  const std::string uri_string = Mono_to_String(uri);
  if (uri_string.find("icon_setting") != std::string::npos) {
    return create_ui_string(g_settings.logo_color_enabled
                                ? AniketosIconPath()
                                : "/system_ex/vsh_asset/onionhen.png");
  }
  if (uri_string.find("//usb") != std::string::npos ||
      uri_string.find("//data") != std::string::npos ||
      uri_string.find("//user//") != std::string::npos) {
    std::string normalized_uri = uri_string;
    size_t pos = 0;
    while ((pos = normalized_uri.find("//", pos)) != std::string::npos)
      normalized_uri.replace(pos, 2, "/");
    return create_ui_string(normalized_uri.c_str());
  }
  return CxmlUri(Instance, uri);
}

void CheckRunningOnMainThread() {}

void Patch_Main_thread_Check(MonoImage *image_core) {
  X5Guard::Diag::Scope scope("MainThreadCheck");

  const uint64_t real_addr = Get_Address_of_Method(
      image_core, "Sce.PlayStation.Core.Runtime", "Diagnostics",
      "CheckRunningOnMainThread", 0);
  if (!real_addr)
    return;

  if (!DetourFunction(real_addr,
                      reinterpret_cast<void *>(&CheckRunningOnMainThread))) {
    X5Guard::Diag::Note(X5Guard::Diag::Kind::Detour,
                        "Diagnostics.CheckRunningOnMainThread/0", false,
                        "DetourFunction failed");
    return;
  }
}
