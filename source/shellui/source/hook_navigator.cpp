/* Copyright (C) 2025 OnionHEN / LightningMods */

#include "hooked_funcs.hpp"
#include "debug_settings_route_runtime.hpp"
#include "external_symbols.hpp"
#include "x5guard/diag.hpp"
#include <chrono>
#include <string>

static constexpr auto kLegacyNavDebounce = std::chrono::milliseconds(750);
static std::chrono::steady_clock::time_point g_last_legacy_nav{};

static bool within_legacy_nav_debounce() {
  const auto now = std::chrono::steady_clock::now();
  if (g_last_legacy_nav.time_since_epoch().count() != 0 &&
      now - g_last_legacy_nav < kLegacyNavDebounce) {
    return true;
  }
  g_last_legacy_nav = now;
  return false;
}

static void clear_legacy_nav_debounce() {
  g_last_legacy_nav = {};
}

static void navigate_legacy_debug_settings() {
  if (within_legacy_nav_debounce())
    return;

  const char* uri_text = shellui_debug_settings_toolbox_uri_simple();
  MonoDomain* domain = mono_domain_get ? mono_domain_get() : nullptr;
  if (!domain)
    domain = Root_Domain;
  if (!domain || !mono_string_new) {
    GoToURI(uri_text);
    return;
  }

  MonoString* uri = mono_string_new(domain, uri_text);
  if (!uri) {
    GoToURI(uri_text);
    return;
  }

  if (boot_orig) {
    if (!boot_orig(uri, 0, nullptr))
      clear_legacy_nav_debounce();
    return;
  }
  if (boot_orig_2) {
    if (!boot_orig_2(uri, 0))
      clear_legacy_nav_debounce();
    return;
  }

  X5Guard::Diag::Note(X5Guard::Diag::Kind::Detour, "BootHelper.Boot", false,
                      "neither overload hooked; GoToURI fallback", "Toolbox");
  GoToURI(uri_text);
}

void DebugSettings_GetModel_Hook(MonoObject* instance, MonoObject* param,
                                 MonoObject* promise) {
  X5Guard::Diag::Scope scope("Toolbox");
  if (!shellui_hooks_are_ready()) {
    if (DebugSettings_GetModel_Orig)
      DebugSettings_GetModel_Orig(instance, param, promise);
    return;
  }

  if (!shellui_debug_settings_uses_old_route()) {
    if (DebugSettings_GetModel_Orig)
      DebugSettings_GetModel_Orig(instance, param, promise);
    return;
  }

  std::string param_text;
  std::string page_id;

  if (param && mono_object_get_class) {
    MonoClass* param_class = mono_object_get_class(param);
    if (param_class) {
      MonoDomain* domain = mono_domain_get ? mono_domain_get() : nullptr;
      if (!domain)
        domain = Root_Domain;
      MonoString* page_key =
          (domain && mono_string_new) ? mono_string_new(domain, "pageId")
                                      : nullptr;

      if (page_key) {
        MonoObject* page_token = Invoke<MonoObject*>(
            nullptr, param_class, param, "GetValue", page_key);
        if (page_token && mono_object_to_string) {
          MonoString* page_string = mono_object_to_string(page_token, nullptr);
          if (page_string)
            page_id = Mono_to_String(page_string);
        }
      }

      MonoString* param_string =
          mono_object_to_string ? mono_object_to_string(param, nullptr)
                                : nullptr;
      if (param_string)
        param_text = Mono_to_String(param_string);
    }
  }

  if (page_id == "id_debug_settings" ||
      param_text.find("id_debug_settings") != std::string::npos) {
    navigate_legacy_debug_settings();
    return;
  }

  if (DebugSettings_GetModel_Orig)
    DebugSettings_GetModel_Orig(instance, param, promise);
}
