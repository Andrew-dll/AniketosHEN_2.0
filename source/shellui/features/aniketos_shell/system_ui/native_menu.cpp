#include "aniketos_shell/system_ui/native_menu.hpp"

#include "aniketos_shell/system_ui/popup_menu.hpp"
#include "system_dialogs_internal.hpp"
#include "x5guard/diag.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace SystemDialogs {
namespace {

using RowKind = NativeMenuItem::Kind;

constexpr float kUnlabelledNumber = -1e30f;

struct NativeRow {
  uint32_t config_handle = 0;
  RowKind kind = RowKind::Button;
  float number = 0;
  int chosen = 0;
  bool present = false;
  bool synced = false;
  std::string title;
  float step = 1;
  float labelled_number = kUnlabelledNumber;
};

uint32_t s_menu_handle = 0;
uint32_t s_anchor_handle = 0;
std::vector<NativeRow> s_rows;
NativeMenuPlacement s_placement;
int s_selected_index = -1;
bool s_seen_open = false;

void release_anchor() {
  if (MonoObject *anchor = Reflect::Target(s_anchor_handle)) {
    Reflect::Call(anchor, "RemoveFromParent", 0);
    Reflect::Call(anchor, "Dispose", 0);
  }
  Reflect::Release(s_anchor_handle);
}

void destroy_menu() {
  for (NativeRow &row : s_rows)
    Reflect::Release(row.config_handle);
  s_rows.clear();
  Reflect::Release(s_menu_handle);
  release_anchor();
  s_selected_index = -1;
  s_seen_open = false;
}

const NativeRow *find_row(int index, RowKind kind) {
  if (index < 0 || static_cast<size_t>(index) >= s_rows.size())
    return nullptr;
  const NativeRow &row = s_rows[static_cast<size_t>(index)];
  return row.kind == kind ? &row : nullptr;
}

bool is_menu_open() {
  return menu_is_open(Reflect::Target(s_menu_handle));
}

MonoObject *create_anchored_menu(MonoObject *scene,
                                 const NativeMenuPlacement &placement) {
  MonoObject *root = property_object(scene, "get_RootWidget");
  if (!root)
    return nullptr;
  MonoClass *menu_class = ui3_class("PopupMenu");
  MonoMethod *constructor =
      menu_class ? find_method_taking(menu_class, ".ctor", 1,
                                      "Sce.PlayStation.PUI.UI3.Widget")
                 : nullptr;
  if (!constructor)
    return nullptr;
  MonoObject *anchor = create(ui3_class("Widget"));
  if (!anchor)
    return nullptr;
  float width = 1920.0f;
  float height = 1080.0f;
  Reflect::FloatProperty(root, "get_Width", &width);
  Reflect::FloatProperty(root, "get_Height", &height);
  float x = placement.left ? placement.margin : width - placement.margin;
  float y = height * 0.5f;
  float one = 1.0f;
  set_property(anchor, "set_X", &x);
  set_property(anchor, "set_Y", &y);
  set_property(anchor, "set_Width", &one);
  set_property(anchor, "set_Height", &one);
  void *arguments[1] = {anchor};
  if (!Reflect::Call(root, "AppendChild", 1, arguments)) {
    Reflect::Call(anchor, "Dispose", 0);
    return nullptr;
  }
  Reflect::Hold(s_anchor_handle, anchor, true);
  MonoObject *menu = mono_object_new(mono_domain_get(), menu_class);
  MonoObject *exception = nullptr;
  if (menu)
    mono_runtime_invoke(constructor, menu, arguments, &exception);
  if (menu && !exception)
    return menu;
  release_anchor();
  return nullptr;
}

float effective_step(const NativeMenuItem &item) {
  return item.step > 0 ? item.step : 1.0f;
}

MonoObject *create_switch_config(const NativeMenuItem &item) {
  MonoObject *config = create(ui3_class("MenuListSwitchConfig"));
  bool value = item.on;
  set_property(config, "set_Value", &value);
  return config;
}

MonoObject *create_slider_config(const NativeMenuItem &item) {
  float minimum = item.minimum;
  float maximum = item.maximum;
  float step = effective_step(item);
  float value = item.number;
  const bool continuous = (maximum - minimum) / step > 16.0f;
  MonoObject *config = create(ui3_class(continuous
                                            ? "MenuListContinuousSliderConfig"
                                            : "MenuListDiscreteSliderConfig"));
  set_property(config, "set_MinValue", &minimum);
  set_property(config, "set_MaxValue", &maximum);
  set_property(config, "set_Step", &step);
  set_property(config, "set_Value", &value);
  return config;
}

MonoObject *create_choice_config(const NativeMenuItem &item,
                                 MonoObject **exception) {
  MonoObject *config = create(ui3_class("MenuListDropdownConfig"));
  MonoMethod *from_text = from_string_operator("MenuListSelectableConfig");
  MonoObject *choices = from_text ? new_list_for(config, "get_Items") : nullptr;
  if (!choices)
    return nullptr;
  MonoMethod *add = Reflect::MethodOf(choices, "Add", 1);
  if (!add)
    return nullptr;
  for (const std::string &name : item.choices) {
    MonoObject *choice = config_from_text(from_text, name, exception);
    if (*exception || !choice)
      return nullptr;
    void *arguments[1] = {choice};
    MonoObject *add_exception = nullptr;
    mono_runtime_invoke(add, choices, arguments, &add_exception);
    if (add_exception) {
      *exception = add_exception;
      return nullptr;
    }
  }
  set_property(config, "set_Items", choices);
  int32_t chosen = item.chosen;
  set_property(config, "set_Value", &chosen);
  return config;
}

MonoObject *create_row_config(const NativeMenuItem &item, MonoMethod *from_text,
                              MonoObject **exception) {
  switch (item.kind) {
  case RowKind::Switch:
    return create_switch_config(item);
  case RowKind::Slider:
    return create_slider_config(item);
  case RowKind::Choice:
    return create_choice_config(item, exception);
  case RowKind::Button:
    break;
  }
  MonoObject *config = config_from_text(from_text, item.title, exception);
  if (config && !*exception)
    set_text_property(config, "set_ButtonTitle", item.value);
  return config;
}

void position_beside_anchor(MonoObject *menu, bool anchor_on_left) {
  int32_t relative = anchor_on_left ? 3 : 1;
  int32_t centered = 2;
  int32_t fit = 1;
  set_property(menu, "set_RelativePosition", &relative);
  set_property(menu, "set_VerticalAlignment", &centered);
  set_property(menu, "set_HorizontalCollisionBehavior", &fit);
  set_property(menu, "set_VerticalCollisionBehavior", &fit);
}

bool show_native_menu(const std::vector<NativeMenuItem> &items,
                      const std::string &header, int focus, MonoObject *scene,
                      Failure &result) {
  const NativeMenuPlacement &placement = s_placement;
  MonoObject *menu = create_anchored_menu(scene, placement);
  const bool anchored = menu != nullptr;
  if (!menu)
    menu = create(ui3_class("PopupMenu"));
  MonoMethod *from_text = from_string_operator("MenuListButtonConfig");
  if (!menu || !from_text) {
    X5Guard::Diag::Note(X5Guard::Diag::Kind::Method,
                        "UI3.MenuListButtonConfig.op_Implicit(string)",
                        from_text != nullptr,
                        menu ? "" : "UI3.PopupMenu not made");
    return result.fail("popup menu classes not found");
  }
  Reflect::Hold(s_menu_handle, menu, true);
  MonoObject *list = new_list_for(menu, "get_ContextItems");
  if (!list)
    return result.fail("cannot create the menu's row list");

  bool first = true;
  for (const NativeMenuItem &item : items) {
    MonoObject *exception = nullptr;
    MonoObject *config = create_row_config(item, from_text, &exception);
    if (exception || !config)
      return result.fail(exception ? "menu row: " + exception_text(exception)
                                   : "menu row could not be created");
    NativeRow row;
    row.config_handle = mono_gchandle_new(config, 0);
    row.kind = item.kind;
    row.number = item.number;
    row.chosen = item.chosen;
    row.title = item.title;
    row.step = effective_step(item);
    s_rows.push_back(row);
    if (item.kind != RowKind::Button)
      set_text_property(config, "set_Title", item.title);
    set_text_property(config, "set_Description", item.description);
    if (first)
      set_text_property(config, "set_Header", header);
    first = false;
    decorate_row(config, item.icon, item.enabled);
    if (!checked_call(list, "Add", config, result))
      return false;
  }
  bool dismiss_on_select = false;
  set_property(menu, "set_DismissOnSelect", &dismiss_on_select);
  if (anchored)
    position_beside_anchor(menu, placement.left);
  float min_width = placement.min_width;
  set_property(menu, "set_MinWidth", &min_width);
  if (!checked_call(menu, "set_ContextItems", list, result))
    return false;
  if (focus > 0 && focus < static_cast<int>(items.size())) {
    int32_t selected_index = focus;
    set_property(menu, "set_SelectedIndex", &selected_index);
  }
  return checked_call(menu, "Open", scene, result);
}

MonoObject *named_descendant(MonoObject *widget, const char *name, int depth) {
  if (!widget || depth > 4)
    return nullptr;
  MonoObject *child = property_object(widget, "get_FirstChild");
  for (int guard = 0; child && guard < 16; ++guard) {
    MonoObject *text = property_object(child, "get_Name");
    if (text && Mono_to_String(reinterpret_cast<MonoString *>(text)) == name)
      return child;
    if (MonoObject *found = named_descendant(child, name, depth + 1))
      return found;
    child = property_object(child, "get_NextSibling");
  }
  return nullptr;
}

void place_card(MonoObject *list) {
  if (s_anchor_handle)
    return;
  MonoObject *frame = property_object(list, "get_Parent");
  MonoObject *root = property_object(frame, "get_Parent");
  float frame_width = 0, frame_height = 0, root_width = 0, root_height = 0;
  const bool measured =
      frame && root && Reflect::FloatProperty(frame, "get_Width", &frame_width) &&
      Reflect::FloatProperty(frame, "get_Height", &frame_height) &&
      Reflect::FloatProperty(root, "get_Width", &root_width) &&
      Reflect::FloatProperty(root, "get_Height", &root_height) &&
      frame_width > 8 && root_width > frame_width;
  if (!measured)
    return;
  float target_x =
      std::round(s_placement.left
                     ? s_placement.margin
                     : root_width - frame_width - s_placement.margin);
  float target_y =
      std::round(std::max(48.0f, (root_height - frame_height) * 0.5f));
  float current_x = 0, current_y = 0;
  Reflect::FloatProperty(frame, "get_X", &current_x);
  Reflect::FloatProperty(frame, "get_Y", &current_y);
  if (std::fabs(current_x - target_x) > 0.5f)
    set_property(frame, "set_X", &target_x);
  if (std::fabs(current_y - target_y) > 0.5f)
    set_property(frame, "set_Y", &target_y);
}

bool sync_slider_row(MonoObject *row, NativeRow &state) {
  bool click_to_edit = false;
  set_property(row, "set_ClickToEdit", &click_to_edit);
  float value = state.number;
  const bool read_value = Reflect::FloatProperty(row, "get_Value", &value);
  if (read_value) {
    if (!state.present) {
      state.synced = false;
      state.labelled_number = kUnlabelledNumber;
    }
    if (!state.synced) {
      if (std::fabs(value - state.number) <= 0.0001f)
        state.synced = true;
      else
        set_property(row, "set_Value", &state.number);
    } else {
      state.number = value;
    }
  }
  if (state.labelled_number == state.number)
    return read_value;
  state.labelled_number = state.number;
  char text[32];
  if (state.step >= 1.0f)
    std::snprintf(text, sizeof(text), "%d",
                  static_cast<int>(std::lround(state.number)));
  else
    std::snprintf(text, sizeof(text), "%.2f",
                  static_cast<double>(state.number));
  set_property(named_descendant(row, "title", 3), "set_Text",
               managed_string(state.title + ":  " + text));
  return read_value;
}

bool sync_choice_row(MonoObject *row, NativeRow &state) {
  int32_t chosen = 0;
  if (!property_value(row, "get_Value", &chosen))
    return false;
  if (!state.present)
    state.synced = false;
  if (!state.synced) {
    if (chosen == state.chosen) {
      state.synced = true;
    } else {
      int32_t wanted = state.chosen;
      set_property(row, "set_Value", &wanted);
    }
  } else {
    state.chosen = chosen;
  }
  return true;
}

void sync_rows(MonoObject *list) {
  std::vector<bool> present(s_rows.size(), false);
  MonoObject *container = named_descendant(list, "ItemContainer", 0);
  MonoObject *entry = property_object(container, "get_FirstChild");
  for (int guard = 0; entry && guard < 64; ++guard) {
    float y = 0, height = 0;
    MonoObject *row = property_object(entry, "get_FirstChild");
    if (row && Reflect::FloatProperty(entry, "get_Y", &y) &&
        Reflect::FloatProperty(entry, "get_Height", &height) && height > 8) {
      const size_t index = static_cast<size_t>(std::lround(y / height));
      if (index < s_rows.size()) {
        NativeRow &state = s_rows[index];
        if (state.kind == RowKind::Slider)
          present[index] = sync_slider_row(row, state);
        else if (state.kind == RowKind::Choice)
          present[index] = sync_choice_row(row, state);
      }
    }
    entry = property_object(entry, "get_NextSibling");
  }
  for (size_t index = 0; index < s_rows.size(); ++index)
    s_rows[index].present = present[index];
}

void maintain_native_menu() {
  MonoObject *list =
      property_object(Reflect::Target(s_menu_handle), "get_ListPanel");
  place_card(list);
  sync_rows(list);
}

}

void note_native_selection(MonoObject *menu, int index, int section) {
  if (menu && section == 0 && Reflect::Target(s_menu_handle) == menu)
    s_selected_index = index;
}

void CloseNativeMenu() {
  MonoObject *menu = Reflect::Target(s_menu_handle);
  if (menu_is_open(menu))
    Reflect::Call(menu, "Close", 0);
  destroy_menu();
}

bool OpenNativeMenu(const std::vector<NativeMenuItem> &items,
                    const std::string &header, int focus, std::string *failure,
                    MonoObject *scene, const NativeMenuPlacement &placement) {
  Failure result{failure};
  if (!PopupMenuAvailable())
    return result.fail("popup menu selection hook not installed");
  if (!scene)
    scene = FocusedScene();
  if (!scene)
    scene = host_scene();
  if (!scene)
    return result.fail("no scene to open the menu on");
  CloseNativeMenu();
  s_placement = placement;
  if (!show_native_menu(items, header, focus, scene, result)) {
    destroy_menu();
    return false;
  }
  s_selected_index = -1;
  s_seen_open = false;
  return true;
}

NativeMenuEvent PollNativeMenu(int *index) {
  if (!s_menu_handle)
    return NativeMenuEvent::None;
  const bool open = is_menu_open();
  if (open)
    maintain_native_menu();
  if (s_selected_index >= 0) {
    if (index)
      *index = s_selected_index;
    s_selected_index = -1;
    return NativeMenuEvent::Selected;
  }
  if (open) {
    s_seen_open = true;
  } else if (s_seen_open) {
    destroy_menu();
    return NativeMenuEvent::Closed;
  }
  return NativeMenuEvent::None;
}

bool NativeMenuSwitch(int index, bool *value) {
  const NativeRow *row = find_row(index, RowKind::Switch);
  return row && value &&
         property_value(Reflect::Target(row->config_handle), "get_Value",
                        value);
}

bool NativeMenuSlider(int index, float *value) {
  const NativeRow *row = find_row(index, RowKind::Slider);
  if (!row || !value)
    return false;
  *value = row->number;
  return true;
}

bool NativeMenuChoice(int index, int *chosen) {
  const NativeRow *row = find_row(index, RowKind::Choice);
  if (!row || !chosen)
    return false;
  *chosen = row->chosen;
  return true;
}

}
