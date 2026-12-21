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

#pragma once

#include <cstdint>
#include <sys/types.h>

#include "monodef.h"

#include "aniketos_shell/core/console_exports.hpp"
#include "aniketos_ui/mono_symbols.hpp"

struct AppMessage {
  static constexpr size_t PAYLOAD_SIZE = 8192;
  uint32_t sender;
  uint32_t msgType;
  char payload[PAYLOAD_SIZE];
  uint32_t payloadSize;
  uint64_t timestamp;
};

typedef struct {
  unsigned int size;
  uint32_t userId;
} SceShellUIUtilLaunchByUriParam;

typedef struct {
  int32_t type;
  int32_t req_id;
  int32_t priority;
  int32_t msg_id;
  int32_t target_id;
  int32_t user_id;
  int32_t unk1;
  int32_t unk2;
  int32_t app_id;
  int32_t error_num;
  int32_t unk3;
  char use_icon_image_uri;
  char message[1024];
  char uri[1024];
  char unkstr[1024];
} OrbisNotificationRequest;

typedef struct {
  uint64_t pad0;
  char version_str[0x1C];
  uint32_t version;
  uint64_t pad1;
} OrbisKernelSwVersion;

struct LncAppParam;

typedef struct app_info {
  uint32_t app_id;
  uint64_t unknown1;
  uint32_t app_type;
  char title_id[10];
  char unknown2[0x3c];
} app_info_t;

typedef int (*SceLncUtilLaunchAppType)(const char* tid,
                                       const char* argv[],
                                       LncAppParam* param);
extern SceLncUtilLaunchAppType sceLncUtilLaunchApp_dyn;

extern MonoDomain* Root_Domain;
extern MonoClass* MemoryStream_IO;

extern int (*sceSystemServiceGetAppIdOfRunningBigApp)(void);
extern int (*sceSystemServiceParamGetInt)(int param_id, int* value);
extern int (*sceSystemServiceGetAppTitleId)(int appid, char* titleid);

extern uint32_t (*sceAppMessagingSendMsg)(uint32_t appId, uint32_t msgType,
                                          const void* msg, size_t msgLength,
                                          uint32_t flags);
extern int (*sceAppMessagingReceiveMsg)(const AppMessage* msg);

extern int (*sceKernelMprotect)(void* addr, size_t len, int prot);
extern int (*sceKernelDebugOutText)(int DBG_CHANNEL, const char* text);
extern int (*sceKernelSendNotificationRequest)(
    int unk1, OrbisNotificationRequest* req, int size, int unk2);
extern int (*sceKernelMkdir)(const char* path, int mode);
extern int (*sceKernelGetProsperoSystemSwVersion)(OrbisKernelSwVersion* sw);
extern int (*scePthreadCreate)(void* thread, const void* attr,
                               void* (*entry)(void*), void* arg,
                               const char* name);

extern int (*sceKernelGetAppInfo)(pid_t pid, app_info_t* info);
extern int (*sceKernelGetProcessName)(int pid, char* name);
extern int (*sceKernelGetCurrentFanDuty)(uint16_t* out_duty,
                                         uint64_t* out_chassis_info);
extern int (*sceKernelJitCreateSharedMemory)(int flags, size_t size,
                                             int protection,
                                             int* destinationHandle);
extern int (*sceKernelJitCreateAliasOfSharedMemory)(int handle, int protection,
                                                    int* destinationHandle);
extern int (*sceKernelJitMapSharedMemory)(int handle, int protection,
                                          void** destination);
extern int (*ioctl)(int, int, void*);
extern int (*sceRegMgrGetInt)(long, int*);

extern int (*sceRemoteplayInitialize)(void*, size_t);
extern int (*sceRemoteplayGeneratePinCode)(uint32_t*);
extern int (*sceRemoteplayConfirmDeviceRegist)(int*, int*);
extern int (*sceRemoteplayNotifyPinCodeError)(int);

extern MonoArray* (*mono_array_new)(MonoDomain* domain, MonoClass* eclass,
                                    uint32_t size);
extern uint32_t (*mono_gchandle_new)(MonoObject* obj, int pinned);
extern void (*mono_gchandle_free)(uint32_t gchandle);
extern MonoClass* (*mono_get_byte_class)();
extern MonoObject* (*mono_vtable_get_static_field_data)(MonoVTable* vt);
extern char* (*mono_array_addr_with_size)(MonoArray* array, int size,
                                          uintptr_t idx);
extern uint64_t (*mono_aot_get_method)(MonoDomain* domain,
                                       MonoMethod* method);
extern void* (*mono_object_unbox)(MonoObject* obj);
extern uint64_t (*mono_compile_method)(MonoMethod* method);
extern const char* (*mono_string_to_utf8)(MonoString* str);
extern void (*mono_free)(void* ptr);
extern MonoDomain* (*mono_get_root_domain)();
extern MonoDomain* (*mono_jit_init_version)(const char* file,
                                            const char* runtime_version);
extern MonoClass* (*mono_class_from_name)(MonoImage* image,
                                          const char* name_space,
                                          const char* name);
extern MonoAssembly* (*mono_domain_assembly_open)(MonoDomain* domain,
                                                  const char* name);
extern MonoImage* (*mono_assembly_get_image)(MonoAssembly* assembly);
extern MonoMethod* (*mono_property_get_get_method)(MonoProperty* prop);
extern MonoMethod* (*mono_property_get_set_method)(MonoProperty* prop);
extern MonoProperty* (*mono_class_get_property_from_name)(MonoClass* klass,
                                                          const char* name);
extern MonoObject* (*mono_runtime_invoke)(MonoMethod* method, void* obj,
                                          void** params, MonoObject** exc);
extern MonoString* (*mono_string_new)(MonoDomain* domain, const char* str);
extern MonoThread* (*mono_thread_attach)(MonoDomain* domain);
extern MonoMethod* (*mono_class_get_method_from_name)(MonoClass* klass,
                                                      const char* name,
                                                      int param_count);
extern void (*mono_runtime_object_init)(MonoObject* obj);
extern MonoClassField* (*mono_class_get_field_from_name)(MonoClass* klass,
                                                         const char* name);
extern void (*mono_field_get_value)(MonoObject* object, MonoClassField* field,
                                    void* value);
extern void (*mono_field_static_set_value)(MonoVTable* vt,
                                           MonoClassField* field, void* value);
extern MonoVTable* (*mono_class_vtable)(MonoDomain* domain, MonoClass* klass);
extern MonoImage* (*mono_image_open_from_data)(char* data, uint32_t data_len,
                                               int need_copy,
                                               MonoImageOpenStatus* status);
extern MonoAssembly* (*mono_assembly_load_from)(MonoImage* image,
                                                const char* fname,
                                                MonoImageOpenStatus* status);
extern MonoDomain* (*mono_domain_get)();
extern void (*mono_set_dirs)(const char*, const char*);
extern void (*mono_assembly_setrootdir)(const char*);
extern void (*mono_thread_detach)(MonoThread* thread);
extern MonoThread* (*mono_thread_current)();
extern void (*mono_jit_set_aot_only)(int aot_only);
extern void (*mono_domain_unload)(MonoDomain* domain);
extern MonoMethodDesc* (*mono_method_desc_new)(const char* name,
                                               int include_namespace);
extern MonoMethod* (*mono_method_desc_search_in_class)(MonoMethodDesc* desc,
                                                       MonoClass* klass);
extern void (*mono_method_desc_free)(MonoMethodDesc* desc);
extern MonoObject* (*mono_object_new)(MonoDomain* domain, MonoClass* klass);
extern MonoObject* (*mono_object_new_specific)(MonoVTable* vtable);
extern MonoClass* (*mono_object_get_class)(MonoObject* obj);
extern MonoString* (*mono_object_to_string)(MonoObject* obj,
                                            MonoObject** exc);
extern void (*mono_raise_exception)(MonoObject* exception);

extern int (*sceShellUIUtilInitialize)(void);
extern int (*sceShellUIUtilLaunchByUri)(
    const char* uri, SceShellUIUtilLaunchByUriParam* Param);

int sceSystemServiceGetAppId(const char* tid);
void KillAllWithName(const char* name, int signal);
