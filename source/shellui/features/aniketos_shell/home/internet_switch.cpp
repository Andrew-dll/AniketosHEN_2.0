#include "aniketos_shell/home/internet_switch.hpp"

#include "hooked_funcs.hpp"
#include "x5guard/diag.hpp"

#include <cstddef>
#include <cstdint>

extern "C" int sceRegMgrSetInt(int entity, int value);

namespace InternetSwitch {
namespace {

MonoMethod *find_static_method(const char *dll, const char *space,
                               const char *klass, const char *method,
                               int parameters) {
  MonoImage *image = getDLLimage(dll);
  MonoClass *type = image ? mono_class_from_name(image, space, klass) : nullptr;
  return type ? mono_class_get_method_from_name(type, method, parameters)
              : nullptr;
}

MonoMethod *find_registry_method(const char *name) {
  return find_static_method("ReactNative.PUI.dll", "ReactNative.SystemMonitor",
                            "SystemMonitorServer", name, 2);
}

bool read_internet_flag_key(int32_t *key) {
  MonoImage *image = getDLLimage("Sce.Vsh.Registry.dll");
  MonoClass *registry =
      image ? mono_class_from_name(image, "Sce.Vsh", "Registry") : nullptr;
  MonoClassField *field =
      registry ? mono_class_get_field_from_name(
                     registry, "SCE_REGMGR_ENT_KEY_NET_COMMON_net_flag")
               : nullptr;
  X5Guard::Diag::Note(X5Guard::Diag::Kind::Field,
                      "Sce.Vsh.Registry.SCE_REGMGR_ENT_KEY_NET_COMMON_net_flag",
                      field != nullptr,
                      !image      ? "Sce.Vsh.Registry.dll not loaded"
                      : !registry ? "Sce.Vsh.Registry class missing"
                                  : "");
  if (!field)
    return false;
  MonoVTable *vtable = mono_class_vtable(mono_domain_get(), registry);
  if (!vtable)
    return false;
  mono_field_static_get_value(vtable, field, key);
  return *key != 0;
}

template <std::size_t N>
void request_network_change(const char *const (&methods)[N]) {
  for (const char *name : methods) {
    MonoMethod *request =
        find_static_method("Sce.Vsh.ShellUI.Legacy.dll",
                           "Sce.Vsh.ShellUI.Settings.NetCtl", "NetCtrlWrapper",
                           name, 0);
    if (!request) {
      X5Guard::Diag::Note(X5Guard::Diag::Kind::Method,
                          "Sce.Vsh.ShellUI.Settings.NetCtl.NetCtrlWrapper",
                          false, name);
      continue;
    }
    MonoObject *exception = nullptr;
    (void)mono_runtime_invoke(request, nullptr, nullptr, &exception);
    if (!exception)
      break;
  }
}

}

bool Read(bool *enabled) {
  X5Guard::Diag::Scope scope("InternetSwitch");
  int32_t key = 0;
  MonoMethod *get = find_registry_method("SceRegMgrGetInt");
  X5Guard::Diag::Note(X5Guard::Diag::Kind::Method,
                      "ReactNative.SystemMonitor.SystemMonitorServer."
                      "SceRegMgrGetInt/2",
                      get != nullptr);
  if (!get || !read_internet_flag_key(&key))
    return false;
  int32_t value = 0;
  void *args[] = {&key, &value};
  MonoObject *exception = nullptr;
  MonoObject *result = mono_runtime_invoke(get, nullptr, args, &exception);
  if (exception || !result ||
      *static_cast<int32_t *>(mono_object_unbox(result)) != 0)
    return false;
  *enabled = value != 0;
  return true;
}

bool Set(bool enabled) {
  X5Guard::Diag::Scope scope("InternetSwitch");
  int32_t key = 0;
  MonoMethod *set = nullptr;
  {
    X5Guard::Diag::Probe probe;
    set = find_registry_method("SceRegMgrSetInt");
    X5Guard::Diag::Note(X5Guard::Diag::Kind::Method,
                        "ReactNative.SystemMonitor.SystemMonitorServer."
                        "SceRegMgrSetInt/2",
                        set != nullptr);
  }
  if (!read_internet_flag_key(&key))
    return false;
  int32_t value = enabled ? 1 : 0;
  int32_t set_result = -1;
  if (set) {
    void *args[] = {&key, &value};
    MonoObject *exception = nullptr;
    MonoObject *result = mono_runtime_invoke(set, nullptr, args, &exception);
    if (!exception && result)
      set_result = *static_cast<int32_t *>(mono_object_unbox(result));
  } else {
    set_result = sceRegMgrSetInt(key, value);
  }
  if (set_result != 0)
    return false;
  static constexpr const char *kConnectMethods[] = {
      "NetCtlConnectWithRetry", "NetCtlConnect", "NetCtlConnectNative"};
  static constexpr const char *kDisconnectMethods[] = {
      "NetCtlDisconnect", "NetCtlDisconnectNative"};
  if (enabled)
    request_network_change(kConnectMethods);
  else
    request_network_change(kDisconnectMethods);
  return true;
}

}
