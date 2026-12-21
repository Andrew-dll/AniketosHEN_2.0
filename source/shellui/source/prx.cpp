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

#include "aniketos_shell/core/shell_features.hpp"
#include "aniketos_shell/core/menu_host.hpp"
#include "aniketos_shell/rn_scripts/rn_reload.hpp"
#include "aniketos_shell/rn_scripts/script_injector.hpp"
#include "debug_settings_route_runtime.hpp"
#include "defs.h"
#include "detour.h"
#include "dynamic_ui_runtime.hpp"
#include "external_symbols.hpp"
#include "homeui_top_nav_patch.hpp"
#include "hooked_funcs.hpp"
#include "plugin_ui_bridge_client.hpp"
#include "proc.h"
#include "toolbox_i18n.hpp"
#include "ucred.h"
#include "x5guard/diag.hpp"
#include "x5guard/native_shields.hpp"

#include <aniketos/notify.h>
#include <aniketos/proc_query.h>
#include <aniketos/ready.h>

#include <atomic>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <string>
#include <unistd.h>

std::string UI3_dec;
std::string legacy_dec;
std::string appsystem_dll;
std::string uilib;
std::string Sysinfo;
std::string display_info;
std::string uilib_dll;
std::string payloads_xml;
std::string debug_settings_xml;
std::string cheats_xml;

MonoImage *pui_img = nullptr;
MonoImage *AppSystem_img = nullptr;
MonoObject *Game = nullptr;
MonoImage *react_common_img = nullptr;

bool hooked = false;
bool is_3xx = false;

extern "C" long ptr_syscall = 0;

void __syscall() {
  asm(".intel_syntax noprefix\n"
      "  mov rax, rdi\n"
      "  mov rdi, rsi\n"
      "  mov rsi, rdx\n"
      "  mov rdx, rcx\n"
      "  mov r10, r8\n"
      "  mov r8,  r9\n"
      "  mov r9,  qword ptr [rsp + 8]\n"
      "  call qword ptr [rip + ptr_syscall]\n"
      "  ret\n");
}

void (*OnRender_orig)(MonoObject *instance) = nullptr;
void (*oUserCustomElementReset)(MonoObject *instance, MonoObject *item) =
    nullptr;
void (*oSettingPageStackOnPopping)(MonoObject *instance, MonoObject *outgoing,
                                   MonoObject *incoming) = nullptr;
void (*Orig_ReloadApp)(MonoString *str) = nullptr;

void ReloadApp(MonoString *str);
void OnRender_Hook(MonoObject *instance);
int KillAppWithReason_Hook(int appId, int reason);

namespace {

constexpr int kSyscallInstrOffset = 0x0A;
constexpr uint32_t kFw3xxMaxExclusive = 0x4000042;

constexpr unsigned kMarkerCheckSec = 2;

constexpr const char *kXorKeyB64 = "U0lTVFIwX0lfU0VFX1lPVQ==";

struct AuthIdGuard {
  pid_t pid;
  uintptr_t old_authid;
  bool active = true;

  AuthIdGuard(pid_t process_id, uintptr_t auth_id)
      : pid(process_id), old_authid(auth_id) {}
  ~AuthIdGuard() {
    if (active)
      set_proc_authid(pid, old_authid);
  }
  void release() { active = false; }

  AuthIdGuard(const AuthIdGuard &) = delete;
  AuthIdGuard &operator=(const AuthIdGuard &) = delete;
};

namespace Diag = X5Guard::Diag;

std::atomic<uint64_t> g_named_target{0};
const char *g_named_hook = nullptr;

void name_next_detour(const char *name, uint64_t target) {
  g_named_hook = name;
  g_named_target.store(target, std::memory_order_release);
}

void note_detour(uint64_t address, int ok, const char *reason) {
  char what[96];
  if (address && g_named_target.load(std::memory_order_acquire) == address)
    std::snprintf(what, sizeof(what), "detour %s", g_named_hook);
  else
    std::snprintf(what, sizeof(what), "detour %#lx",
                  static_cast<unsigned long>(address));
  Diag::Note(Diag::Kind::Detour, what, ok != 0, reason ? reason : "");
}

bool report_hook_failure(const char *name, const char *notify_key,
                         const char *reason, bool required) {
  if (!required)
    return true;
  notify(notify_key);
  Diag::FeatureOff(Diag::Component(), std::string(reason) + name);
  return false;
}

template <typename Fn>
bool install_detour(const char *name, uint64_t target, void *hook, Fn &out_orig,
                    bool required) {
  if (!target) {
    Diag::Note(Diag::Kind::Symbol, name, false, "hook target address is null");
    return report_hook_failure(name, "notify.hook.target",
                               "required hook target missing: ", required);
  }

  name_next_detour(name, target);
  if (!InstallDetour(target, hook, reinterpret_cast<void **>(&out_orig))) {
    return report_hook_failure(name, "notify.hook.install",
                               "required detour failed: ", required);
  }

  return true;
}

template <typename Fn>
bool install_detour_native(const char *name, void *target, void *hook,
                           Fn &out_orig, bool required) {
  return install_detour(name, reinterpret_cast<uint64_t>(target), hook,
                        out_orig, required);
}

struct ShellImages {
  MonoImage *legacy = nullptr;
  MonoImage *mscorlib = nullptr;
  MonoImage *react_pui = nullptr;
  MonoImage *app_system = nullptr;
  MonoImage *core = nullptr;
  MonoImage *capture_menu = nullptr;
  MonoImage *lnc = nullptr;
  MonoImage *react_common = nullptr;
  MonoImage *rn_shell = nullptr;
  MonoImage *pui = nullptr;
};

MonoImage *require_dll(const char *name) {
  MonoImage *img = getDLLimage(name);
  if (!img)
    notify("notify.hook.load_assembly");
  return img;
}

bool resolve_native_symbols(pid_t pid) {
  const int libkernelsys = get_module_handle(pid, "libkernel_sys.sprx");
  ConsoleExports::Resolve(pid);
  KERNEL_DLSYM(libkernelsys, sceKernelDebugOutText);
  KERNEL_DLSYM(libkernelsys, sceKernelMkdir);
  KERNEL_DLSYM(libkernelsys, scePthreadCreate);
  KERNEL_DLSYM(libkernelsys, sceKernelMprotect);
  KERNEL_DLSYM(libkernelsys, sceKernelSendNotificationRequest);
  KERNEL_DLSYM(libkernelsys, sceKernelGetProsperoSystemSwVersion);
  KERNEL_DLSYM(libkernelsys, sceKernelGetAppInfo);
  KERNEL_DLSYM(libkernelsys, sceKernelGetProcessName);
  KERNEL_DLSYM(libkernelsys, sceKernelGetCurrentFanDuty);
  KERNEL_DLSYM(libkernelsys, sceKernelGetHwModelName);
  KERNEL_DLSYM(libkernelsys, sceKernelGetHwSerialNumber);
  KERNEL_DLSYM(libkernelsys, sceKernelGetCpuFrequency);

  aniketos_notify_set_send(+[](int32_t device, void *req, size_t size,
                              int32_t blocking) -> int32_t {
    if (!sceKernelSendNotificationRequest)
      return -1;
    return sceKernelSendNotificationRequest(
        device, static_cast<OrbisNotificationRequest *>(req),
        static_cast<int>(size), blocking);
  });

  KERNEL_DLSYM(libSceKernelHandle, sceKernelJitCreateSharedMemory);
  KERNEL_DLSYM(libSceKernelHandle, sceKernelJitCreateAliasOfSharedMemory);
  KERNEL_DLSYM(libSceKernelHandle, sceKernelJitMapSharedMemory);
  KERNEL_DLSYM(libSceKernelHandle, ioctl);
  KERNEL_DLSYM(libSceKernelHandle, __sys_regmgr_call);

  {
    static __attribute__((used)) long getpid = 0;
    KERNEL_DLSYM(libSceKernelHandle, getpid);
    if (!getpid)
      return false;
    ptr_syscall = getpid + kSyscallInstrOffset;
  }

  const int shellui_util = get_module_handle(pid, "libSceShellUIUtil.sprx");
  KERNEL_DLSYM(shellui_util, sceShellUIUtilLaunchByUri);
  KERNEL_DLSYM(shellui_util, sceShellUIUtilInitialize);

  const int system_service =
      get_module_handle(pid, "libSceSystemService.sprx");
  KERNEL_DLSYM(system_service, sceSystemServiceGetAppIdOfRunningBigApp);
  KERNEL_DLSYM(system_service, sceSystemServiceParamGetInt);
  KERNEL_DLSYM(system_service, sceSystemServiceGetAppTitleId);
  KERNEL_DLSYM(system_service, sceShellCoreUtilGetFreeSizeOfUserPartition);
  KERNEL_DLSYM(system_service,
               sceShellCoreUtilGetEffectiveTotalSizeOfUserPartition);

  const int reg = get_module_handle(pid, "libSceRegMgr.sprx");
  KERNEL_DLSYM(reg, sceRegMgrGetInt);

  const int remoteplay = get_module_handle(pid, "libSceRemoteplay.sprx");
  KERNEL_DLSYM(remoteplay, sceRemoteplayInitialize);
  KERNEL_DLSYM(remoteplay, sceRemoteplayGeneratePinCode);
  KERNEL_DLSYM(remoteplay, sceRemoteplayConfirmDeviceRegist);
  KERNEL_DLSYM(remoteplay, sceRemoteplayNotifyPinCodeError);

  return sceKernelGetProsperoSystemSwVersion != nullptr;
}

bool resolve_mono_symbols(pid_t pid) {
  const int libmono = get_module_handle(pid, "libmonosgen-2.0.sprx");

  KERNEL_DLSYM(libmono, mono_object_to_string);
  KERNEL_DLSYM(libmono, mono_get_root_domain);
  KERNEL_DLSYM(libmono, mono_property_get_get_method);
  KERNEL_DLSYM(libmono, mono_property_get_set_method);
  KERNEL_DLSYM(libmono, mono_class_get_property_from_name);
  KERNEL_DLSYM(libmono, mono_class_from_name);
  KERNEL_DLSYM(libmono, mono_raise_exception);
  KERNEL_DLSYM(libmono, mono_runtime_invoke);
  KERNEL_DLSYM(libmono, mono_array_new);
  KERNEL_DLSYM(libmono, mono_string_new);
  KERNEL_DLSYM(libmono, mono_jit_set_aot_only);
  KERNEL_DLSYM(libmono, mono_jit_init_version);
  KERNEL_DLSYM(libmono, mono_object_new);
  KERNEL_DLSYM(libmono, mono_object_unbox);
  KERNEL_DLSYM(libmono, mono_set_dirs);
  KERNEL_DLSYM(libmono, mono_compile_method);
  KERNEL_DLSYM(libmono, mono_assembly_get_image);
  KERNEL_DLSYM(libmono, mono_domain_assembly_open);
  KERNEL_DLSYM(libmono, mono_get_byte_class);
  KERNEL_DLSYM(libmono, mono_thread_attach);
  KERNEL_DLSYM(libmono, mono_object_get_class);
  KERNEL_DLSYM(libmono, mono_vtable_get_static_field_data);
  KERNEL_DLSYM(libmono, mono_class_get_method_from_name);
  KERNEL_DLSYM(libmono, mono_class_get_field_from_name);
  KERNEL_DLSYM(libmono, mono_field_get_value);
  KERNEL_DLSYM(libmono, mono_aot_get_method);
  KERNEL_DLSYM(libmono, mono_field_static_set_value);
  KERNEL_DLSYM(libmono, mono_assembly_setrootdir);
  KERNEL_DLSYM(libmono, mono_free);
  KERNEL_DLSYM(libmono, mono_gchandle_new);
  KERNEL_DLSYM(libmono, mono_gchandle_free);
  KERNEL_DLSYM(libmono, mono_image_open_from_data);
  KERNEL_DLSYM(libmono, mono_runtime_object_init);
  KERNEL_DLSYM(libmono, mono_domain_get);
  KERNEL_DLSYM(libmono, mono_assembly_load_from);
  KERNEL_DLSYM(libmono, mono_method_desc_new);
  KERNEL_DLSYM(libmono, mono_method_desc_search_in_class);
  KERNEL_DLSYM(libmono, mono_method_desc_free);
  KERNEL_DLSYM(libmono, mono_object_new_specific);
  KERNEL_DLSYM(libmono, mono_thread_detach);
  KERNEL_DLSYM(libmono, mono_array_addr_with_size);
  KERNEL_DLSYM(libmono, mono_thread_current);
  KERNEL_DLSYM(libmono, mono_class_vtable);
  KERNEL_DLSYM(libmono, mono_domain_unload);
  KERNEL_DLSYM(libmono, mono_string_to_utf8);
  ResolveReflectionSymbols(libmono);

  return mono_object_to_string && mono_get_root_domain &&
         mono_property_get_get_method && mono_property_get_set_method &&
         mono_class_get_property_from_name && mono_class_from_name &&
         mono_raise_exception && mono_runtime_invoke && mono_array_new &&
         mono_string_new && mono_jit_set_aot_only && mono_jit_init_version &&
         mono_object_new && mono_object_unbox && mono_set_dirs &&
         mono_compile_method && mono_assembly_get_image &&
         mono_domain_assembly_open && mono_get_byte_class && mono_thread_attach &&
         mono_object_get_class && mono_vtable_get_static_field_data &&
         mono_class_get_method_from_name && mono_class_get_field_from_name &&
         mono_field_get_value && mono_aot_get_method &&
         mono_field_static_set_value && mono_assembly_setrootdir && mono_free &&
         mono_gchandle_new && mono_gchandle_free && mono_image_open_from_data &&
         mono_runtime_object_init && mono_domain_get &&
         mono_assembly_load_from && mono_method_desc_new &&
         mono_method_desc_search_in_class && mono_method_desc_free &&
         mono_object_new_specific && mono_thread_detach &&
         mono_array_addr_with_size && mono_thread_current &&
         mono_class_vtable && mono_domain_unload && mono_string_to_utf8;
}

void init_resource_names() {
  payloads_xml = base64_decode(
      "U2NlLlZzaC5TaGVsbFVJLkxlZ2FjeS5zcmMuU2NlLlZzaC5T"
      "aGVsbFVJLlNldHRpbmdzLlBsdWdpbnMucGF5bG9hZHMueG1s");
  cheats_xml = base64_decode(
      "U2NlLlZzaC5TaGVsbFVJLkxlZ2FjeS5zcmMuU2NlLlZzaC5Ta"
      "GVsbFVJLlNldHRpbmdzLlBsdWdpbnMuY2hlYXRzLnhtbA==");
  debug_settings_xml = base64_decode(
      "U2NlLlZzaC5TaGVsbFVJLkxlZ2FjeS5zcmMuU2NlLlZzaC5TaGVsbFVJLlNldHRpbmdzLlBs"
      "dWdpbnMuRGVidWdTZXR0aW5ncy5kYXRhLmRlYnVnX3NldHRpbmdzLnhtbA==");

  legacy_dec = base64_decode("U2NlLlZzaC5TaGVsbFVJLkxlZ2FjeS5kbGw=");
  UI3_dec = base64_decode("U2NlLlZzaC5TaGVsbFVJLlNldHRpbmdzLkNvcmVVSTM=");
  appsystem_dll = base64_decode("U2NlLlZzaC5TaGVsbFVJLkFwcFN5c3RlbS5kbGw=");
  uilib = base64_decode("U2NlLlZzaC5VSUxpYg==");
  Sysinfo = base64_decode("U3lzdGVtU29mdHdhcmVWZXJzaW9uSW5mbw==");
  display_info = base64_decode("c2V0X0Rpc3BsYXlWZXJzaW9u");
  uilib_dll = base64_decode(
      "L3N5c3RlbV9leC9jb21tb25fZXgvbGliL1NjZS5Wc2guVUlMaWIuZGxs");
}

bool init_version_string(const OrbisKernelSwVersion &sw) {
  const char enc_ver[] = "\x12\x27\x3a\x3f\x37\x44\x30\x3a\x17\x16\x0b\x65";
  const std::string key = base64_decode(kXorKeyB64);
  const auto dev_ver_bytes =
      encrypt_decrypt(reinterpret_cast<const unsigned char *>(enc_ver),
                      sizeof(enc_ver) - 1, key);
  std::string dec_ver(dev_ver_bytes.begin(), dev_ver_bytes.end());
  dec_ver += ANIKETOSHEN_VERSION;

  std::string final_ver;
#if PUBLIC_TEST == 1
  final_ver = dec_ver + "-PUBLIC_TEST (" + sw.version_str + " )";
#elif PRE_RELEASE == 1
  final_ver = dec_ver + " PRE_RELEASE (" + sw.version_str + " )";
#else
  final_ver = dec_ver + " (" + sw.version_str + " )";
#endif
  return SetVersionString(final_ver.c_str());
}

bool load_shell_images(ShellImages &out) {
  out.legacy = require_dll(legacy_dec.c_str());
  out.mscorlib = require_dll("mscorlib.dll");
  out.react_pui = require_dll("ReactNative.PUI.dll");
  out.app_system = require_dll(appsystem_dll.c_str());
  out.core = require_dll("Sce.PlayStation.Core.dll");
  out.capture_menu = require_dll("Sce.Vsh.ShellUI.CaptureMenu.dll");

  out.lnc = getDLLimage("Sce.Vsh.LncUtilWrapper.dll");
  if (!out.lnc)
    notify("notify.hook.lnc_image");

  out.react_common = require_dll("ReactNative.Vsh.Common.dll");
  out.rn_shell = require_dll("Sce.Vsh.ShellUI.ReactNativeShellApp.dll");
  out.pui = require_dll("Sce.PlayStation.PUI.dll");

  AppSystem_img = out.app_system;
  react_common_img = out.react_common;
  pui_img = out.pui;

  return out.legacy && out.mscorlib && out.react_pui && out.app_system &&
         out.core && out.capture_menu && out.react_common && out.rn_shell &&
         out.pui;
}

bool resolve_game_container(MonoImage *app_system) {
  MonoClass *layer_manager =
      mono_class_from_name(app_system, "Sce.Vsh.ShellUI.AppSystem",
                           "LayerManager");
  if (!Diag::Note(Diag::Kind::Class,
                  "Sce.Vsh.ShellUI.AppSystem.LayerManager",
                  layer_manager != nullptr,
                  "not in Sce.Vsh.ShellUI.AppSystem.dll")) {
    notify("notify.hook.layer_manager");
    return false;
  }

  MonoMethod *find = mono_class_get_method_from_name(
      layer_manager, "FindContainerSceneByPath", 1);
  if (!Diag::Note(Diag::Kind::Method,
                  "LayerManager.FindContainerSceneByPath/1", find != nullptr,
                  "class found, no such method/1")) {
    notify("notify.hook.find_scene");
    return false;
  }

  MonoString *path_arg = mono_string_new(mono_domain_get(), "Game");
  void *args[1] = {path_arg};
  MonoObject *exception = nullptr;
  Game = mono_runtime_invoke(find, nullptr, args, &exception);

  if (exception) {
    notify("notify.hook.find_scene_exc");
    return false;
  }
  if (!Game) {
    notify("notify.hook.game_scene");
    return false;
  }

  return true;
}

struct MonoHookSpec {
  const char *name;
  MonoImage *image;
  const char *name_space;
  const char *klass;
  const char *method;
  int argc;
  void *hook;
  void **orig;
  bool required;
};

bool install_mono_hook(const MonoHookSpec &h) {
  const uint64_t addr =
      Get_Address_of_Method(h.image, h.name_space, h.klass, h.method, h.argc);
  if (!addr) {
    return report_hook_failure(h.name, "notify.hook.target",
                               "required hook target missing: ", h.required);
  }
  name_next_detour(h.name, addr);
  if (!InstallDetour(addr, h.hook, h.orig)) {
    return report_hook_failure(h.name, "notify.hook.install",
                               "required detour failed: ", h.required);
  }
  return true;
}

bool install_hooks(const ShellImages &img) {
  Diag::Scope scope("CoreHooks");

  Patch_Main_thread_Check(img.core);

  if (!Diag::Note(Diag::Kind::Symbol, "libSceRegMgr:sceRegMgrGetInt",
                  sceRegMgrGetInt != nullptr, "dlsym returned null")) {
    notify("notify.hook.regmgr");
    Diag::FeatureOff("CoreHooks", "sceRegMgrGetInt not resolved");
    return false;
  }
  if (!install_detour_native("sceRegMgrGetInt",
                             reinterpret_cast<void *>(sceRegMgrGetInt),
                             reinterpret_cast<void *>(&sceRegMgrGetInt_hook),
                             sceRegMgrGetInt, true))
    return false;

  const MonoHookSpec mono_hooks[] = {
      {"OptionMenu.createJson", img.rn_shell,
       "ReactNative.Modules.ShellUI.HomeUI", "OptionMenu", "createJson", 8,
       reinterpret_cast<void *>(&createJson_hook),
       reinterpret_cast<void **>(&createJson), true},
      {"GamePad.GetData", img.core, "Sce.PlayStation.Core.Input", "GamePad",
       "GetData", 1, reinterpret_cast<void *>(&GetData_hook),
       reinterpret_cast<void **>(&GetData), false},
      {"SettingsPlugin.CxmlUri", img.legacy, UI3_dec.c_str(), "SettingsPlugin",
       "CxmlUri", 1, reinterpret_cast<void *>(&CxmlUri_Hook),
       reinterpret_cast<void **>(&CxmlUri), false},
      {"MenuListItem.set_IconImage", img.pui, "Sce.PlayStation.PUI.UI3",
       "MenuListItem", "set_IconImage", 1,
       reinterpret_cast<void *>(&MenuListItem_SetIconImage_Hook),
       reinterpret_cast<void **>(&MenuListItem_SetIconImage), false},
      {"SettingPage.OnPressed", img.legacy, UI3_dec.c_str(), "SettingPage",
       "OnPressed", 2, reinterpret_cast<void *>(&OnPress_Hook),
       reinterpret_cast<void **>(&oOnPress), false},
      {"SettingPage.OnCreating", img.legacy, UI3_dec.c_str(), "SettingPage",
       "OnCreating", 1, reinterpret_cast<void *>(&OnPreCreate_Hook),
       reinterpret_cast<void **>(&oOnPreCreate), false},
      {"SettingPage.OnActivated", img.legacy, UI3_dec.c_str(), "SettingPage",
       "OnActivated", 1,
       reinterpret_cast<void *>(&SettingPageOnActivated_Hook),
       reinterpret_cast<void **>(&oSettingPageOnActivated), false},
      {"SettingList.Cleanup", img.legacy, UI3_dec.c_str(), "SettingList",
       "Cleanup", 0, reinterpret_cast<void *>(&SettingListCleanup_Hook),
       reinterpret_cast<void **>(&oSettingListCleanup), false},
      {"UserCustomElementUI.Reset", img.legacy, UI3_dec.c_str(),
       "UserCustomElementUI", "Reset", 1,
       reinterpret_cast<void *>(&UserCustomElementReset_Hook),
       reinterpret_cast<void **>(&oUserCustomElementReset), false},
      {"SettingPageStack.OnPopping", img.legacy, UI3_dec.c_str(),
       "SettingPageStack", "OnPopping", 2,
       reinterpret_cast<void *>(&SettingPageStackOnPopping_Hook),
       reinterpret_cast<void **>(&oSettingPageStackOnPopping), false},
      {"SettingsPlugin.GetString", img.legacy, UI3_dec.c_str(),
       "SettingsPlugin", "GetString", 1,
       reinterpret_cast<void *>(&GetString_Hook),
       reinterpret_cast<void **>(&oGetString), true},
      {"EventManager.OnShareButton", img.capture_menu,
       "Sce.Vsh.ShellUI.CaptureMenu", "EventManager", "OnShareButton", 1,
       reinterpret_cast<void *>(&OnShareButton),
       reinterpret_cast<void **>(&OnShareButton_orig), false},
  };

  for (const MonoHookSpec &h : mono_hooks) {
    if (!install_mono_hook(h))
      return false;
  }

  {
    Diag::Scope scope("HomeTopNav");
    install_homeui_top_nav_hooks(img.react_pui);
  }
  {
    Diag::Scope scope("ShellFeatures");
    ShellFeatures::Install(img.react_pui, img.pui);
  }
  {
    Diag::Scope scope("NativeShields");
    X5Guard::InstallNativeShields();
  }

  if (shellui_debug_settings_uses_old_route()) {
    Diag::Scope scope("Toolbox");
    (void)install_mono_hook(
        {"[DBG-GETMODEL] GetModel", img.rn_shell,
         "ReactNative.Modules.ShellUI.Settings", "DebugSettingsModule",
         "GetModel", 2,
         reinterpret_cast<void *>(&DebugSettings_GetModel_Hook),
         reinterpret_cast<void **>(&DebugSettings_GetModel_Orig), false});
  }

  if (img.lnc) {
    Diag::Scope scope("LncUtil");
    (void)install_mono_hook(
        {"LncUtilWrapper.LaunchApp", img.lnc, "Sce.Vsh.LncUtil",
         "LncUtilWrapper", "LaunchApp", 4, reinterpret_cast<void *>(&LaunchApp),
         reinterpret_cast<void **>(&LaunchApp_orig), false});
    const uint64_t kill_addr = Get_Address_of_Method(
        img.lnc, "Sce.Vsh.LncUtil", "LncUtilWrapper", "KillAppWithReason", 2);
    if (kill_addr) {
      name_next_detour("LncUtilWrapper.KillAppWithReason", kill_addr);
      if (!DetourFunction(
              kill_addr, reinterpret_cast<void *>(&KillAppWithReason_Hook))) {
        notify("notify.hook.kill_app");
        Diag::FeatureOff("LncUtil", "KillAppWithReason detour failed");
      }
    }
  } else {
    Diag::FeatureOff("LncUtil", "Sce.Vsh.LncUtilWrapper.dll not loaded");
  }

  {
    Diag::Scope scope("RnpsDecrypt");
    if (!Diag::Note(Diag::Kind::Symbol, "libkernel:ioctl", ioctl != nullptr,
                    "dlsym returned null")) {
      notify("notify.hook.rnps_find");
      Diag::FeatureOff("RnpsDecrypt",
                       "ioctl not resolved: ShellUI module stops");
      return false;
    }
    name_next_detour("ioctl", reinterpret_cast<uintptr_t>(ioctl));
    if (!DetourFunction(reinterpret_cast<uintptr_t>(ioctl),
                        reinterpret_cast<void *>(&ioctl_hook))) {
      notify("notify.hook.rnps_detour");
      Diag::FeatureOff("RnpsDecrypt",
                       "ioctl detour failed: ShellUI module stops");
      return false;
    }
  }

  {
    Diag::Scope scope("BootHook");
    bool boot3 = false;
    {
      Diag::Probe probe;
      boot3 = install_mono_hook(
                  {"BootHelper.Boot(3)", img.app_system,
                   "Sce.Vsh.ShellUI.AppSystem", "BootHelper", "Boot", 3,
                   reinterpret_cast<void *>(&uri_boot_hook),
                   reinterpret_cast<void **>(&boot_orig), false}) &&
              boot_orig;
    }
    if (!boot3) {
      if (!install_mono_hook(
              {"BootHelper.Boot(2)", img.app_system,
               "Sce.Vsh.ShellUI.AppSystem", "BootHelper", "Boot", 2,
               reinterpret_cast<void *>(&uri_boot_hook_2),
               reinterpret_cast<void **>(&boot_orig_2), false}) ||
          !boot_orig_2) {
        notify("notify.hook.boot");
        Diag::FeatureOff("BootHook", "BootHelper.Boot/3 and /2 both failed");
      }
    }
  }

  {
    Diag::Scope scope("Capture");
    bool capture4 = false;
    {
      Diag::Probe probe;
      capture4 = install_mono_hook(
                     {"CaptureScreen(4)", img.capture_menu,
                      "Sce.Vsh.ShellUI.CaptureMenu", "CaptureController",
                      "CaptureScreen", 4,
                      reinterpret_cast<void *>(&CaptureScreen_old),
                      reinterpret_cast<void **>(&CaptureScreen_orig_old),
                      false}) &&
                 CaptureScreen_orig_old;
    }
    if (!capture4) {
      if (!install_mono_hook(
              {"CaptureScreen(5)", img.capture_menu,
               "Sce.Vsh.ShellUI.CaptureMenu", "CaptureController",
               "CaptureScreen", 5,
               reinterpret_cast<void *>(&CaptureScreen_new),
               reinterpret_cast<void **>(&CaptureScreen_orig_new), false}) ||
          !CaptureScreen_orig_new) {
        notify("notify.hook.capture");
        Diag::FeatureOff(
            "Capture", "CaptureController.CaptureScreen/4 and /5 both failed");
      }
    }
  }

  {
    Diag::Scope scope("ResourceStream");
    const char *klass = is_3xx ? "Assembly" : "RuntimeAssembly";
    const uint64_t method = Get_Address_of_Method(
        img.mscorlib, "System.Reflection", klass, "GetManifestResourceStream",
        1);
    if (!method) {
      notify("notify.hook.master");
      Diag::FeatureOff(
          "ResourceStream",
          std::string("System.Reflection.") + klass +
              ".GetManifestResourceStream/1 missing: ShellUI module stops");
      return false;
    }
    if (!install_mono_hook(
            {"GetManifestResourceStream", img.mscorlib, "System.Reflection",
             klass, "GetManifestResourceStream", 1,
             reinterpret_cast<void *>(&GetManifestResourceStream_Hook),
             reinterpret_cast<void **>(&GetManifestResourceStream_Original),
             true}))
      return false;
  }

  {
    Diag::Scope scope("OnRender");
    if (!install_mono_hook(
            {"PUI.Application.Update", img.pui, "Sce.PlayStation.PUI",
             "Application", "Update", 0, reinterpret_cast<void *>(&OnRender_Hook),
             reinterpret_cast<void **>(&OnRender_orig), false}) ||
        !OnRender_orig)
      Diag::FeatureOff("OnRender", "PUI.Application.Update hook failed: "
                                   "every per-frame feature is off");
  }

  return true;
}

void setup_proc_hooks() {
  aniketos_proc_set_sce_hooks(
      [](int pid, char *name) -> int {
        return sceKernelGetProcessName ? sceKernelGetProcessName(pid, name) : -1;
      },
      [](pid_t pid, void *info) -> int {
        return sceKernelGetAppInfo
                   ? sceKernelGetAppInfo(pid, static_cast<app_info_t *>(info))
                   : -1;
      },
      []() -> int {
        return sceSystemServiceGetAppIdOfRunningBigApp
                   ? sceSystemServiceGetAppIdOfRunningBigApp()
                   : -1;
      });
}

constexpr char kModuleActiveEnv[] = "ANIKETOSHEN_SHELLUI_MODULE";
using GetEnvFn = char *(*)(const char *);
using SetEnvFn = int (*)(const char *, const char *, int);
SetEnvFn s_shellui_setenv = nullptr;
char s_claim_name[64] = {};

bool claim_shellui(pid_t pid) {
  const int libc = get_module_handle(pid, "libSceLibcInternal.sprx");
  const auto get_env = reinterpret_cast<GetEnvFn>(
      kernel_dynlib_dlsym(-1, libc, "getenv"));
  const auto set_env = reinterpret_cast<SetEnvFn>(
      kernel_dynlib_dlsym(-1, libc, "setenv"));
  s_shellui_setenv = (get_env && set_env) ? set_env : nullptr;
  const char *active = get_env ? get_env(kModuleActiveEnv) : nullptr;
  if (active && active[0] == '1')
    return false;
  std::snprintf(s_claim_name, sizeof(s_claim_name),
                ANIKETOS_READY_TOOLBOX_CLAIM_FMT, static_cast<int>(pid));
  if (!aniketos_ready_claim(s_claim_name)) {
    if (errno == EEXIST) {
      s_claim_name[0] = '\0';
      return false;
    }
    s_claim_name[0] = '\0';
  }
  if (s_shellui_setenv)
    s_shellui_setenv(kModuleActiveEnv, "1", 1);
  return true;
}

void release_shellui() {
  if (s_shellui_setenv)
    s_shellui_setenv(kModuleActiveEnv, "0", 1);
  if (s_claim_name[0])
    aniketos_ready_clear(s_claim_name);
  aniketos_ready_clear(ANIKETOS_READY_TOOLBOX_LOADING);
}

int start_failed(const char *reason) {
  release_shellui();
  Diag::FeatureOff("ShellUI", reason);
  (void)Diag::WriteReport();
  return -1;
}

void run_keep_alive() {
  const pid_t self = getpid();
  while (true) {
    sleep(kMarkerCheckSec);
    if (!aniketos_ready_matches_pid(ANIKETOS_READY_TOOLBOX, self)) {
      (void)aniketos_ready_signal_pid(ANIKETOS_READY_TOOLBOX, self);
      if (s_claim_name[0])
        (void)aniketos_ready_claim(s_claim_name);
    }
  }
}

}

int main(int argc, char const *argv[]) {
  (void)argc;
  (void)argv;

  if (hooked)
    return 0;

  const pid_t pid = getpid();
  AuthIdGuard auth(pid, set_ucred_to_ptrace());

  const bool first_copy = claim_shellui(pid);

  if (first_copy)
    aniketos_ready_signal_pid(ANIKETOS_READY_TOOLBOX_LOADING, pid);

  if (!resolve_native_symbols(pid)) {
    if (!first_copy)
      return 0;
    release_shellui();
    return -1;
  }

  if (!first_copy)
    return 0;
  ConsoleExports::LogResolved();

  aniketos_detour_set_observer(&note_detour);
  Diag::Scope start_scope("ShellUI");

  if (!resolve_mono_symbols(pid))
    return start_failed("libmonosgen symbols missing");

  init_resource_names();

  OrbisKernelSwVersion sw{};
  if (sceKernelGetProsperoSystemSwVersion(&sw) != 0)
    return start_failed("firmware version could not be read");
  is_3xx = (sw.version < kFw3xxMaxExclusive);
  shellui_configure_debug_settings_route(sw.version);
  aniketos::shellui::dynamic_ui::configure(sw.version);
  (void)aniketos::shellui::plugin_ui_bridge::start();

  if (!mono_get_root_domain)
    return start_failed("mono_get_root_domain missing");

  if (!LoadSettings())
    return start_failed("settings could not be loaded");

  Root_Domain = mono_get_root_domain();
  if (!Root_Domain)
    return start_failed("no root domain");
  mono_thread_attach(Root_Domain);

  if (!init_version_string(sw))
    return start_failed("version string could not be set");

  ShellImages images;
  if (!load_shell_images(images))
    return start_failed("a required assembly image is missing");
  if (!resolve_game_container(images.app_system))
    return start_failed("LayerManager Game container scene not found");

  {
    Diag::Scope scope("ShellMenu");
    if (!AniketosShell::Initialize(images.app_system, images.pui))
      Diag::FeatureOff("ShellMenu", "AniketosShell::Initialize failed");
  }

  shellui_hooks_begin_install();
  if (!install_hooks(images)) {
    shellui_hooks_publish_failed();
    return start_failed("a required hook could not be installed");
  }

  set_proc_authid(pid, auth.old_authid);
  auth.release();

  setup_proc_hooks();

  toolbox_i18n::apply_system_or_ui_lang(g_settings.ui_lang);

  shellui_hooks_publish_ready();

  shellui_note_hooks_published();
  ShellFeatures::StartWorkers();

  shellui_request_home_reload();

  shellui_request_presence_reload(6000, false);
  for (int waited = 0; waited < 5000; waited += 10) {
    if (shellui_home_reload_applied() && ScriptInjector::HomeAlive())
      break;
    usleep(10 * 1000);
  }
  hooked = true;
  (void)aniketos_ready_signal_pid(ANIKETOS_READY_TOOLBOX, pid);
  run_keep_alive();
  return 0;
}
