#include "aniketos_shell/core/embedded_assets.hpp"
#include "aniketos_theme/icon_color.hpp"
#include "aniketos_ui/mono_reflect.hpp"
#include "hooked_funcs.hpp"
#include <aniketos/notify.h>

#include <string>

void (*MenuListItem_SetIconImage)(MonoObject *item, MonoObject *asset) = nullptr;

void MenuListItem_SetIconImage_Hook(MonoObject *item, MonoObject *asset) {
  if (MenuListItem_SetIconImage)
    MenuListItem_SetIconImage(item, asset);
  AniketosTheme::IconColor::MenuIconSet(item);
  if (!shellui_hooks_are_ready() || !item || !asset || !mono_object_to_string)
    return;

  const std::string target_icon = g_settings.logo_color_enabled
                                      ? AniketosIconPath()
                                      : ANIKETOS_NOTIFY_ICON_PATH;
  if (target_icon.empty())
    return;

  MonoObject *exception = nullptr;
  MonoString *asset_string = mono_object_to_string(asset, &exception);
  if (exception || !asset_string)
    return;
  const std::string asset_name = Mono_to_String(asset_string);
  if (asset_name.find(target_icon) != std::string::npos)
    return;

  bool is_settings_row =
      asset_name.find("icon_setting") != std::string::npos;
  if (!is_settings_row) {
    MonoMethod *get_name = AniketosUI::Reflect::MethodOf(item, "get_Name", 0);
    MonoObject *name =
        get_name ? mono_runtime_invoke(get_name, item, nullptr, &exception)
                 : nullptr;
    if (!name || exception)
      return;
    is_settings_row = Mono_to_String(reinterpret_cast<MonoString *>(name)) ==
                      "id_debug_settings";
  }
  if (!is_settings_row)
    return;

  MonoMethod *set_icon_uri =
      AniketosUI::Reflect::MethodOf(item, "set_IconUri", 1);
  if (!set_icon_uri)
    return;
  void *arguments[1] = {
      mono_string_new(mono_domain_get(), target_icon.c_str())};
  mono_runtime_invoke(set_icon_uri, item, arguments, &exception);
}
