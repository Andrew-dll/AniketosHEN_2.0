/* Copyright (C) 2025 OnionHEN / LightningMods */

#pragma once

#include "hook_lifecycle.hpp"
#include "shellui_state.hpp"
#include "shellui_types.hpp"
#include <aniketos/platform.h>
#include <aniketos/proc_query.h>
#include <cstdint>
#include <type_traits>

enum GamePadButtons {
  None = 0,
  Left = 1U,
  Up = 2U,
  Right = 4U,
  Down = 8U,
  Square = 16U,
  Triangle = 32U,
  Circle = 64U,
  Cross = 128U,
  Start = 256U,
  Select = 512U,
  Option = 256U,
  L1 = 1024U,
  R1 = 2048U,
  L2 = 4096U,
  R2 = 8192U,
  L3 = 16384U,
  R3 = 32768U,
  Enter = 65536U,
  Back = 131072U,
  TouchPad = 262144U,
  Move = 524288U,
  Intercepted = 2147483648U
};

struct GamePadData {
  bool Skip = false;
  GamePadButtons Buttons = GamePadButtons(0);
  GamePadButtons ButtonsPrev = GamePadButtons(0);
  GamePadButtons ButtonsDown = GamePadButtons(0);
  GamePadButtons ButtonsUp = GamePadButtons(0);
  float AnalogLeftX = 0.0f;
  float AnalogLeftY = 0.0f;
  float AnalogRightX = 0.0f;
  float AnalogRightY = 0.0f;
};

struct ioctl_C0105203_args {
  void* buffer;
  int size;
  int error;
};

typedef struct _dirdesc {
  int dd_fd;
  long dd_loc;
  long dd_size;
  char* dd_buf;
  int dd_len;
  long dd_seek;
  long dd_rewind;
  int dd_flags;
  struct pthread_mutex* dd_lock;
  struct _telldir* dd_td;
} DIR;

extern "C" DIR* opendir(const char*);
extern "C" struct dirent* readdir(DIR*);
extern "C" int closedir(DIR*);

void notify(const char* text, ...);

extern uint64_t (*GetManifestResourceStream_Original)(uint64_t inst,
                                                      MonoString* FileName);
extern void (*DebugSettings_GetModel_Orig)(MonoObject* instance,
                                           MonoObject* param,
                                           MonoObject* promise);
extern void (*OnShareButton_orig)(MonoObject* data);
extern void (*CaptureScreen_orig_old)(MonoObject* inst, int userId,
                                      long deviceId, int capType,
                                      MonoObject* capacityInfo);
extern void (*CaptureScreen_orig_new)(MonoObject* inst, int userId,
                                      long deviceId, int capType,
                                      MonoString* format,
                                      MonoObject* capInfo);
extern int (*LaunchApp_orig)(MonoString* titleId, uint64_t* args, int argsSize,
                             LaunchAppParam* param);
extern void (*OnRender_orig)(MonoObject* instance);
extern void (*Orig_ReloadApp)(MonoString* str);
extern MonoMethod* set_value_method;
extern MonoImage* react_common_img;

std::string Mono_to_String(MonoString* str);
std::string GetPropertyValue(MonoObject* element, const char* propertyName);
std::string base64_decode(const std::string& encoded_string);
std::vector<unsigned char> encrypt_decrypt(const unsigned char* data,
                                           size_t size,
                                           const std::string& key);
void ReloadRNPSApp(const char* title_id);

void generate_payload_xml(std::string& xml_buffer);
void generate_payload_config_xml(std::string& xml_buffer,
                                 const std::string& payload_id);
void generate_overlay_metrics_xml(std::string& xml_buffer);
void generate_overlay_metric_xml(std::string& xml_buffer,
                                 const std::string& metric_id);
void generate_account_xml(std::string& xml_buffer);
void generate_toolbox_xml(std::string& new_xml);
void Patch_Main_thread_Check(MonoImage* image_core);
uint64_t Get_Address_of_Method(MonoImage* Assembly_Image, const char* Name_Space,
                               const char* Class_Name, const char* Method_Name,
                               int Param_Count);
uint64_t Get_Address_of_Method(MonoImage* Assembly_Image, MonoClass* klass,
                               const char* Method_Name, int Param_Count);
uint64_t GetManifestResourceStream_Hook(uint64_t inst, MonoString* FileName);
void DebugSettings_GetModel_Hook(MonoObject* instance, MonoObject* param,
                                 MonoObject* promise);
MonoObject* New_Mono_XML_From_String(std::string xml_doc, MonoDomain* domain);
bool LoadSettings();
bool SaveSettings();
void apply_overlay_layout();
void apply_overlay_layout(float screen_w, float screen_h);
bool resolve_root_dimensions(MonoObject* root, float* screen_w,
                             float* screen_h);
void settings_commit(bool reload_main = false, bool reload_util = false);
void shellui_request_home_reload(void);
void shellui_poll_home_reload(void);
void shellui_poll_cheat_progress(void);
void shellui_poll_plugin_progress(void);
bool SetVersionString(const char* str);

template <typename Result>
Result Get_Property(MonoClass* klass, MonoObject* instance,
                    const char* property_name) {
  if (!klass)
    return Result();
  MonoProperty* property =
      mono_class_get_property_from_name(klass, property_name);
  if (!property)
    return Result();
  MonoMethod* getter = mono_property_get_get_method(property);
  if (!getter)
    return Result();
  const uint64_t thunk = mono_compile_method(getter);
  if (!thunk)
    return Result();
  if (instance) {
    auto method = reinterpret_cast<Result (*)(MonoObject*)>(thunk);
    return method(instance);
  }
  auto method = reinterpret_cast<Result (*)()>(thunk);
  return method();
}

template <typename Result>
Result Get_Property(MonoImage* assembly_image, const char* name_space,
                    const char* class_name, MonoObject* instance,
                    const char* property_name) {
  return Get_Property<Result>(
      mono_class_from_name(assembly_image, name_space, class_name), instance,
      property_name);
}

template <typename Value>
void Set_Property(MonoClass* klass, MonoObject* instance,
                  const char* property_name, Value value) {
  if (!klass || !instance)
    return;
  MonoProperty* property =
      mono_class_get_property_from_name(klass, property_name);
  if (!property)
    return;
  MonoMethod* setter = mono_property_get_set_method(property);
  if (!setter)
    return;
  const uint64_t thunk = mono_compile_method(setter);
  if (!thunk)
    return;
  auto method = reinterpret_cast<void (*)(MonoObject*, Value)>(thunk);
  method(instance, value);
}

template <typename Value>
void Set_Property_Invoke(MonoClass* klass, MonoObject* instance,
                         const char* property_name, Value value) {
  if (!klass || !instance)
    return;
  MonoProperty* property =
      mono_class_get_property_from_name(klass, property_name);
  if (!property)
    return;
  MonoMethod* setter = mono_property_get_set_method(property);
  if (!setter)
    return;
  void* argument = nullptr;
  if constexpr (std::is_pointer_v<Value>)
    argument = const_cast<void*>(static_cast<const void*>(value));
  else
    argument = &value;
  void* arguments[] = {argument};
  mono_runtime_invoke(setter, instance, arguments, nullptr);
}

template <typename Result, typename... Args>
Result Invoke(MonoImage* assembly_image, MonoClass* klass, MonoObject* instance,
              const char* method_name, Args... args) {
  const uint64_t thunk = Get_Address_of_Method(
      assembly_image, klass, method_name, static_cast<int>(sizeof...(Args)));
  if (!thunk)
    return Result();
  if (instance) {
    auto method = reinterpret_cast<Result (*)(MonoObject*, Args...)>(thunk);
    return method(instance, args...);
  }
  auto method = reinterpret_cast<Result (*)(Args...)>(thunk);
  return method(args...);
}

extern int (*oOnPress)(MonoObject* Instance, MonoObject* element, MonoObject* e);
extern int (*oOnPreCreate)(MonoObject* Instance, MonoObject* element);
extern void (*oSettingPageOnActivated)(MonoObject*, int);
extern void (*oSettingListCleanup)(MonoObject*);
extern void (*oUserCustomElementReset)(MonoObject* Instance, MonoObject* item);
extern void (*oSettingPageStackOnPopping)(MonoObject* Instance,
                                          MonoObject* outgoing,
                                          MonoObject* incoming);
extern MonoString* (*CxmlUri)(MonoObject* obj, MonoString* uri);

extern bool (*boot_orig)(MonoString* uri, int opt,
                         MonoString* titleIdForBootAction);
extern bool (*boot_orig_2)(MonoString* uri, int opt);
extern GamePadData (*GetData)(int deviceIndex);
extern MonoString* (*oGetString)(MonoObject* Instance, MonoString* str);
extern void (*createJson)(MonoObject*, MonoObject* array, MonoString* id,
                          MonoString* label, MonoString* actionUrl,
                          MonoString* actionId, MonoString* messageId,
                          MonoObject* subMenu, bool enable);

extern int (*__sys_regmgr_call)(long, long, int*, int*, long);

extern std::string cheats_xml;
extern std::string UI3_dec;
extern std::string legacy_dec;
extern std::string uilib;
extern std::string Sysinfo;
extern std::string display_info;
extern std::string uilib_dll;
extern std::string payloads_xml;
extern std::string debug_settings_xml;
extern MonoImage* pui_img;
extern MonoImage* AppSystem_img;
extern MonoObject* Game;

MonoObject* CreateUIColor(float r, float g, float b, float a);
MonoObject* CreateUIColorBoxed(float r, float g, float b, float a);
MonoObject* CreateUIFont(int size, int style, int weight);
MonoObject* CreateLabel(const char* name, float x, float y, const char* text,
                        MonoObject* font, int horzAlign, int vertAlign, float r,
                        float g, float b, float a);
void Widget_Append_Child(MonoObject* widget, MonoObject* child);
MonoObject* New_Object(MonoClass* Klass);
MonoString* GetString_Hook(MonoObject* Instance, MonoString* str);
int OnPress_Hook(MonoObject* Instance, MonoObject* element, MonoObject* e);
int OnPreCreate_Hook(MonoObject* Instance, MonoObject* element);
void SettingPageOnActivated_Hook(MonoObject*, int);
void SettingListCleanup_Hook(MonoObject*);
void UserCustomElementReset_Hook(MonoObject* Instance, MonoObject* item);
void SettingPageStackOnPopping_Hook(MonoObject* Instance, MonoObject* outgoing,
                                    MonoObject* incoming);
MonoImage* getDLLimage(const char* dll_file);
MonoString* CxmlUri_Hook(MonoObject* obj, MonoString* uri);
extern void (*MenuListItem_SetIconImage)(MonoObject* item, MonoObject* asset);
void MenuListItem_SetIconImage_Hook(MonoObject* item, MonoObject* asset);
void GoToURI(const char* uri);
bool Get_Running_App_TID(std::string& title_id, int& BigAppid);
void generate_cheats_xml(std::string& new_xml, std::string& not_open_tid,
                         bool running_as_debug_settings,
                         bool show_while_not_open);
int usbpath();
extern "C" int sceUserServiceGetForegroundUser(int* uid);
bool uri_boot_hook(MonoString* uri, int opt,
                   MonoString* titleIdForBootAction);
bool uri_boot_hook_2(MonoString* uri, int opt);
GamePadData GetData_hook(int deviceIndex);
void OnShareButton(MonoObject* data);
void CaptureScreen_old(MonoObject* inst, int userId, long deviceId, int capType,
                       MonoObject* capInfo);
void CaptureScreen_new(MonoObject* inst, int userId, long deviceId, int capType,
                       MonoString* format, MonoObject* capInfo);
int ioctl_hook(int fd, unsigned long request, void* argp);
int LaunchApp(MonoString* titleId, uint64_t* args, int argsSize,
              LaunchAppParam* param);
int sceRegMgrGetInt_hook(long regid, int* out_val);
void createJson_hook(MonoObject* inst, MonoObject* array, MonoString* id,
                     MonoString* label = nullptr,
                     MonoString* actionUrl = nullptr,
                     MonoString* actionId = nullptr,
                     MonoString* messageId = nullptr,
                     MonoObject* subMenu = nullptr, bool enable = true);
