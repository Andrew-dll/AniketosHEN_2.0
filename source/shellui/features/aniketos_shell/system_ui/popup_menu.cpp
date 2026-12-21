#include "aniketos_shell/system_ui/popup_menu.hpp"

#include "system_dialogs_internal.hpp"
#include "x5guard/diag.hpp"

#include <aniketos/detour.h>
#include <utility>

namespace SystemDialogs {
namespace {

uint32_t s_menu_handle = 0;
std::vector<uint32_t> s_top_entry_handles;
int s_selected_index = -1;
std::vector<std::pair<uint32_t, std::string>> s_submenu_entry_handles;
std::string s_selected_submenu_id;
bool s_menu_stays_open = false;
bool s_menu_was_open = false;
uint32_t s_menu_serial = 0;

using NotifyItemSelected = void (*)(MonoObject *, MonoObject *, int, int);
NotifyItemSelected s_notify_item_selected_original = nullptr;

void record_submenu_choice(MonoObject *menu, int index, int section) {
  int32_t section_value = section;
  int32_t row_value = index;
  void *arguments[2] = {&section_value, &row_value};
  MonoObject *config = nullptr;
  if (!Reflect::Call(menu, "GetMenuListItemConfig", 2, arguments, &config) ||
      !config)
    return;
  for (const auto &entry : s_submenu_entry_handles) {
    if (Reflect::Target(entry.first) == config) {
      s_selected_submenu_id = entry.second;
      return;
    }
  }
}

void notify_item_selected_hook(MonoObject *menu, MonoObject *args, int index,
                               int section) {
  MonoObject *popup = Reflect::Target(s_menu_handle);
  if (menu && popup == menu && section == 0 && index >= 0 &&
      static_cast<size_t>(index) < s_top_entry_handles.size())
    s_selected_index = index;
  note_native_selection(menu, index, section);
  if (menu && s_menu_handle && !s_submenu_entry_handles.empty() &&
      popup != menu)
    record_submenu_choice(menu, index, section);
  if (s_notify_item_selected_original)
    s_notify_item_selected_original(menu, args, index, section);
}

void clear_menu_entries() {
  for (uint32_t &handle : s_top_entry_handles)
    Reflect::Release(handle);
  s_top_entry_handles.clear();
  for (auto &entry : s_submenu_entry_handles)
    Reflect::Release(entry.first);
  s_submenu_entry_handles.clear();
  s_selected_submenu_id.clear();
}

MonoObject *build_row_config(const MenuEntry &entry, MonoMethod *from_text,
                             bool top_level, Failure &result) {
  MonoObject *exception = nullptr;
  MonoObject *config = nullptr;
  if (!entry.children.empty()) {
    config = create(ui3_class("MenuListSubmenuConfig"));
    if (!config) {
      result.fail("cannot create a submenu");
      return nullptr;
    }
    MonoObject *rows = new_list_for(config, "get_Items");
    if (!rows) {
      result.fail("cannot create the submenu row list");
      return nullptr;
    }
    set_text_property(config, "set_Title", entry.title);
    for (const MenuEntry &child : entry.children) {
      MonoObject *row = build_row_config(child, from_text, false, result);
      if (!row || !checked_call(rows, "Add", row, result))
        return nullptr;
    }
    set_property(config, "set_Items", rows);
  } else if (entry.is_switch) {
    config = create(ui3_class("MenuListSwitchConfig"));
    if (config) {
      set_text_property(config, "set_Title", entry.title);
      bool value = entry.value;
      set_property(config, "set_Value", &value);
    }
  } else {
    config = config_from_text(from_text, entry.title, &exception);
  }
  if (exception || !config) {
    result.fail(exception ? "popup menu entry: " + exception_text(exception)
                          : "cannot create popup menu entry");
    return nullptr;
  }
  const uint32_t handle = mono_gchandle_new(config, 0);
  if (top_level)
    s_top_entry_handles.push_back(handle);
  else
    s_submenu_entry_handles.emplace_back(handle, entry.id);
  set_text_property(config, "set_Header", entry.header);
  decorate_row(config, entry.icon, entry.enabled);
  return config;
}

bool populate_popup(MonoObject *menu, const std::vector<MenuEntry> &entries,
                    const std::string &header, Failure &result) {
  MonoMethod *from_text = from_string_operator("MenuListButtonConfig");
  if (!menu || !from_text) {
    X5Guard::Diag::Note(X5Guard::Diag::Kind::Method,
                        "UI3.MenuListButtonConfig.op_Implicit(string)",
                        from_text != nullptr,
                        menu ? "" : "UI3.PopupMenu not made");
    return result.fail("popup menu classes not found");
  }
  MonoObject *list = new_list_for(menu, "get_ContextItems");
  if (!list)
    return result.fail("cannot create the popup menu entry list");
  clear_menu_entries();
  bool first_row = true;
  for (const MenuEntry &entry : entries) {
    MonoObject *config = build_row_config(entry, from_text, true, result);
    if (!config) {
      clear_menu_entries();
      return false;
    }
    if (first_row)
      set_text_property(config, "set_Header", header);
    first_row = false;
    if (!checked_call(list, "Add", config, result)) {
      clear_menu_entries();
      return false;
    }
  }
  if (!checked_call(menu, "set_ContextItems", list, result)) {
    clear_menu_entries();
    return false;
  }
  return true;
}

void focus_popup_row(MonoObject *menu, int focus, size_t row_count) {
  if (focus <= 0 || static_cast<size_t>(focus) >= row_count)
    return;
  int32_t selected_index = focus;
  set_property(menu, "set_SelectedIndex", &selected_index);
}

MonoObject *entry_config_at(int index) {
  if (index < 0 || static_cast<size_t>(index) >= s_top_entry_handles.size())
    return nullptr;
  return Reflect::Target(s_top_entry_handles[static_cast<size_t>(index)]);
}

}

void Install(MonoImage *pui) {
  X5Guard::Diag::Scope scope("PopupMenu");
  if (s_notify_item_selected_original)
    return;
  if (!pui) {
    X5Guard::Diag::FeatureOff("PopupMenu", "Sce.PlayStation.PUI image missing");
    return;
  }
  MonoClass *menu_base = mono_class_from_name(pui, kUi3, "PopupMenuBase");
  X5Guard::Diag::Note(X5Guard::Diag::Kind::Class,
                      "Sce.PlayStation.PUI.UI3.PopupMenuBase",
                      menu_base != nullptr);
  const uint64_t address =
      menu_base ? Get_Address_of_Method(pui, menu_base, "NotifyItemSelected", 3)
                : 0;
  const bool installed =
      address &&
      InstallDetour(address,
                    reinterpret_cast<void *>(&notify_item_selected_hook),
                    reinterpret_cast<void **>(&s_notify_item_selected_original));
  if (!installed) {
    s_notify_item_selected_original = nullptr;
    X5Guard::Diag::FeatureOff("PopupMenu",
                              address ? "PopupMenuBase.NotifyItemSelected/3 "
                                        "not hooked"
                                      : "PopupMenuBase.NotifyItemSelected/3 "
                                        "not found");
  }
}

bool PopupMenuAvailable() { return s_notify_item_selected_original != nullptr; }

bool ShowPopupMenu(const std::vector<MenuEntry> &entries,
                   const std::string &header, std::string *failure,
                   MonoObject *scene, bool stay_open, int focus) {
  Failure result{failure};
  if (!PopupMenuAvailable())
    return result.fail("popup menu selection hook not installed");
  if (!scene)
    scene = host_scene();
  if (!scene)
    return result.fail("no Home scene to open the menu on");
  ClosePopupMenu();
  MonoObject *menu = create(ui3_class("PopupMenu"));
  if (!populate_popup(menu, entries, header, result))
    return false;
  bool dismiss_on_select = !stay_open;
  set_property(menu, "set_DismissOnSelect", &dismiss_on_select);
  focus_popup_row(menu, focus, entries.size());
  if (!checked_call(menu, "Open", scene, result)) {
    clear_menu_entries();
    return false;
  }
  Reflect::Hold(s_menu_handle, menu, true);
  s_selected_index = -1;
  s_menu_stays_open = stay_open;
  s_menu_was_open = false;
  ++s_menu_serial;
  return true;
}

uint32_t PopupMenuSerial() { return s_menu_serial; }

bool PopupMenuOpen() { return menu_is_open(Reflect::Target(s_menu_handle)); }

bool PopupMenuDismissed() {
  if (!s_menu_handle || !s_menu_stays_open)
    return false;
  MonoObject *menu = Reflect::Target(s_menu_handle);
  if (menu_is_open(menu)) {
    s_menu_was_open = true;
    return false;
  }
  if (menu && !s_menu_was_open)
    return false;
  Reflect::Release(s_menu_handle);
  s_menu_stays_open = false;
  s_menu_was_open = false;
  s_selected_index = -1;
  clear_menu_entries();
  return true;
}

void ClosePopupMenu() {
  MonoObject *menu = Reflect::Target(s_menu_handle);
  if (menu_is_open(menu))
    Reflect::Call(menu, "Close", 0);
  Reflect::Release(s_menu_handle);
  s_menu_stays_open = false;
  s_menu_was_open = false;
  s_selected_index = -1;
  clear_menu_entries();
}

bool PopupMenuSwitchValue(int index, bool *value) {
  return value && Reflect::Target(s_menu_handle) &&
         property_value(entry_config_at(index), "get_Value", value);
}

void SetPopupMenuSwitch(int index, bool value) {
  if (MonoObject *config = entry_config_at(index))
    set_property(config, "set_Value", &value);
}

void SetPopupMenuEntryIcon(int index, const std::string &icon) {
  if (MonoObject *config = entry_config_at(index))
    set_property(config, "set_IconUri", managed_string(icon));
}

bool PollPopupMenu(int *index) {
  if (s_selected_index < 0 || !index)
    return false;
  *index = s_selected_index;
  s_selected_index = -1;
  if (!s_menu_stays_open) {
    MonoObject *menu = Reflect::Target(s_menu_handle);
    if (menu_is_open(menu))
      Reflect::Call(menu, "Close", 0);
    Reflect::Release(s_menu_handle);
    s_menu_was_open = false;
    clear_menu_entries();
  }
  return true;
}

bool PollPopupSubmenu(std::string *id) {
  if (s_selected_submenu_id.empty() || !id)
    return false;
  *id = s_selected_submenu_id;
  s_selected_submenu_id.clear();
  return true;
}

}
