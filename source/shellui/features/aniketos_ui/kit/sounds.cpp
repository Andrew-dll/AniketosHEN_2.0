/* Kabuki kit sounds. Adapted from Kabuki
 * (https://github.com/stupiditytries/kabuki-ps5, src/shellui/native-worker.inc),
 * Copyright (C) stupiditytries, GPL-3.0-or-later. */
#include "aniketos_ui/kit/sounds.hpp"

#include "aniketos_ui/kit/mono_util.hpp"
#include "aniketos_ui/mono_reflect.hpp"
#include "hooked_funcs.hpp"
#include "shellui_types.hpp"

namespace AniketosUI::Kit {
namespace {

constexpr int kSoundCount = static_cast<int>(Sound::Slider) + 1;
constexpr const char *kResourcePrefix = "aniketos_kit";
constexpr const char *kResourceFile = "Sce.PlayStation.PUI_UI3.rco";
constexpr const char *kAssetPrefixes[] = {"cxml://aniketos_kit/",
                                          "cxml://ui3/"};

struct Route {
  const char *file;
  const char *system;
};

constexpr Route kRoutes[kSoundCount] = {
    {"snd_focus_move", "OptionMenuCursorMove"},
    {"snd_enter", "ButtonDecideNormally"},
    {"snd_cancel", "CancelBackByShortcutKey"},
    {"snd_open_control_center", "MenuOpenType1"},
    {"snd_close_control_center", "CancelBackByShortcutKey"},
    {"snd_open_option_menu", "OptionMenuOpen"},
    {"snd_close_option_menu", "OptionMenuClose"},
    {"snd_switch_on", "SwitchOn"},
    {"snd_switch_off", "SwitchOff"},
    {"snd_slider_level_meter", "Slider"},
};

struct State {
  bool bound = false;
  bool resource_attempted = false;
  bool resource_registered = false;
  MonoClass *asset_class = nullptr;
  MonoMethod *asset_ctor = nullptr;
  MonoMethod *asset_play = nullptr;
  MonoMethod *register_resource = nullptr;
  MonoMethod *unregister_resource = nullptr;
  MonoMethod *app_instance = nullptr;
  MonoMethod *app_sound = nullptr;
  MonoMethod *play_script = nullptr;
  MonoMethod *play_type = nullptr;
  MonoClass *sound_type = nullptr;
  uint32_t assets[kSoundCount] = {};
  bool asset_tried[kSoundCount] = {};
  bool script_off[kSoundCount] = {};
  bool type_off[kSoundCount] = {};
};

State state;

void bind() {
  if (state.bound)
    return;
  MonoImage *pui = getDLLimage("Sce.PlayStation.PUI.dll");
  if (!pui)
    return;
  state.bound = true;
  state.asset_class =
      mono_class_from_name(pui, "Sce.PlayStation.PUI", "SoundAsset");
  state.asset_ctor = Exact(state.asset_class, ".ctor", {"System.String"});
  state.asset_play = Exact(state.asset_class, "Play", {});
  MonoClass *loader =
      mono_class_from_name(pui, "Sce.PlayStation.PUI", "CxmlLoader");
  state.register_resource = Exact(
      loader, "RegisterResourceFileFromSystemExVshAsset",
      {"System.String", "System.String"});
  state.unregister_resource =
      Exact(loader, "UnregisterResourceFile", {"System.String"});
  MonoClass *app =
      mono_class_from_name(pui, "Sce.PlayStation.PUI", "Application");
  state.app_instance = Exact(app, "get_Instance", {});
  state.app_sound = Exact(app, "get_SystemSound", {});
  MonoClass *system =
      mono_class_from_name(pui, "Sce.PlayStation.PUI", "SystemSound");
  state.play_script =
      Exact(system, "Play", {"System.String", "System.Boolean"});
  state.play_type = Exact(
      app, "PlaySystemSound", {"Sce.PlayStation.PUI.SystemSoundType", nullptr});
  state.sound_type =
      mono_class_from_name(pui, "Sce.PlayStation.PUI", "SystemSoundType");
}

void register_resources() {
  if (state.resource_attempted || !state.register_resource)
    return;
  state.resource_attempted = true;
  ManagedText prefix(kResourcePrefix);
  ManagedText file(kResourceFile);
  void *args[] = {prefix.Get(), file.Get()};
  if (!prefix.Get() || !file.Get() ||
      !Try(state.register_resource, nullptr, args)) {
    state.resource_attempted = false;
    return;
  }
  state.resource_registered = true;
}

uint32_t asset_for(int index) {
  if (state.asset_tried[index])
    return state.assets[index];
  state.asset_tried[index] = true;
  if (!state.asset_class || !state.asset_ctor || !state.asset_play ||
      !mono_domain_get || !mono_object_new || !mono_gchandle_new ||
      !mono_gchandle_get_target || !mono_gchandle_free)
    return 0;
  register_resources();
  for (const char *prefix : kAssetPrefixes) {
    const std::string uri_text = std::string(prefix) + kRoutes[index].file;
    ManagedText uri(uri_text.c_str());
    MonoObject *asset = mono_object_new(mono_domain_get(), state.asset_class);
    if (!asset || !uri.Get())
      continue;
    const uint32_t pin = mono_gchandle_new(asset, 1);
    if (!pin)
      continue;
    void *args[] = {uri.Get()};
    if (Try(state.asset_ctor, asset, args)) {
      state.assets[index] = pin;
      return pin;
    }
    mono_gchandle_free(pin);
  }
  return 0;
}

MonoObject *application() {
  MonoObject *app = nullptr;
  if (!state.app_instance || !Try(state.app_instance, nullptr, nullptr, &app))
    return nullptr;
  return app;
}

}

void PlaySound(Sound sound) {
  const int index = static_cast<int>(sound);
  if (index < 0 || index >= kSoundCount || !g_settings.vsh_menu_sounds)
    return;
  bind();
  if (const uint32_t asset = asset_for(index)) {
    if (Try(state.asset_play, mono_gchandle_get_target(asset), nullptr))
      return;
    mono_gchandle_free(asset);
    state.assets[index] = 0;
  }
  MonoObject *app = application();
  if (!app)
    return;
  if (!state.script_off[index] && state.play_script && state.app_sound) {
    MonoObject *system = nullptr;
    const std::string script =
        std::string("psfx_") + (kRoutes[index].file + 4);
    ManagedText name(script.c_str());
    int32_t force = 1;
    void *args[] = {name.Get(), &force};
    if (Try(state.app_sound, app, nullptr, &system) && system && name.Get() &&
        Try(state.play_script, system, args))
      return;
    state.script_off[index] = true;
  }
  int32_t type = -1;
  if (!state.type_off[index] && state.play_type &&
      AniketosUI::Reflect::EnumValue(state.sound_type,
                                     kRoutes[index].system, &type)) {
    void *args[] = {&type, nullptr};
    if (Try(state.play_type, app, args))
      return;
  }
  state.type_off[index] = true;
}

void ReleaseSounds() {
  for (int i = 0; i < kSoundCount; ++i) {
    if (state.assets[i])
      mono_gchandle_free(state.assets[i]);
    state.assets[i] = 0;
    state.asset_tried[i] = false;
    state.script_off[i] = false;
    state.type_off[i] = false;
  }
  if (state.resource_registered && state.unregister_resource) {
    ManagedText prefix(kResourcePrefix);
    if (prefix.Get()) {
      void *args[] = {prefix.Get()};
      Try(state.unregister_resource, nullptr, args);
    }
  }
  state.resource_registered = false;
  state.resource_attempted = false;
}

}
