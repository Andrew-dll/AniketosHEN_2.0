/* Copyright (C) 2026 AniketosHEN */

#include "aniketos_theme/tiles/space_switcher_labels.hpp"
#include "home_tiles_internal.hpp"

#include "aniketos_shell/home/home_tabs.hpp"
#include "aniketos_shell/home/home_tabs_store.hpp"
#include "aniketos_theme/mono_text.hpp"
#include "external_symbols.hpp"
#include "hooked_funcs.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace AniketosTheme::SpaceSwitcherLabels {
namespace {

using namespace HomeTiles;

constexpr const char *kSharedFocusLayerId = "experience-switcher-focus-layer";
constexpr int kGamesTab = 0;
constexpr int kMediaTab = 1;

struct TabLabelLayout {
  uint32_t handle = 0;
  float stock_x = 0.0f;
  float stock_width = 0.0f;
};

struct BoundLabel {
  uint32_t handle = 0;
  int tab = 0;
};

struct TabFocusPadding {
  uint32_t handle = 0;
  int stock_left = 0;
  int stock_right = 0;
  int applied_left = -1;
  int applied_right = -1;
};

std::vector<uint32_t> s_root_handles;
std::vector<uint32_t> s_focus_handles;
std::vector<BoundLabel> s_bound_labels;
std::vector<TabLabelLayout> s_label_layouts;
std::vector<TabFocusPadding> s_focus_paddings;

MonoObject *parent_of(MonoObject *object) {
  if (!object || !mono_object_get_class || !mono_class_get_method_from_name ||
      !mono_runtime_invoke)
    return nullptr;
  MonoClass *klass = mono_object_get_class(object);
  if (!klass)
    return nullptr;
  static constexpr const char *kParentGetters[] = {
      "get_Parent", "get_ParentBase", "get_LayoutParent",
      "get_NativeParent"};
  struct Getters {
    MonoClass *klass = nullptr;
    MonoMethod *methods[std::size(kParentGetters)]{};
  };
  static Getters cache[32];
  static size_t next = 0;
  Getters *entry = std::find_if(std::begin(cache), std::end(cache),
                                [klass](const Getters &known) {
                                  return known.klass == klass;
                                });
  if (entry == std::end(cache)) {
    entry = &cache[next];
    next = (next + 1) % std::size(cache);
    *entry = Getters{};
    entry->klass = klass;
    for (size_t i = 0; i < std::size(kParentGetters); ++i)
      entry->methods[i] =
          mono_class_get_method_from_name(klass, kParentGetters[i], 0);
  }
  for (MonoMethod *getter : entry->methods) {
    if (!getter)
      continue;
    MonoObject *exception = nullptr;
    MonoObject *parent =
        mono_runtime_invoke(getter, object, nullptr, &exception);
    if (!exception && parent)
      return parent;
  }
  return nullptr;
}

bool derives_from(MonoObject *object, MonoClass *base) {
  if (!object || !base || !mono_object_get_class || !mono_class_get_parent)
    return false;
  for (MonoClass *klass = mono_object_get_class(object); klass;
       klass = mono_class_get_parent(klass)) {
    if (klass == base)
      return true;
  }
  return false;
}

bool is_home_space_switcher(const std::string &test_id) {
  return test_id.find(kSharedFocusLayerId) != std::string::npos ||
         test_id.find("space-switcher-game") != std::string::npos ||
         test_id.find("space-switcher-media") != std::string::npos;
}

void remember_space_switcher_root(MonoObject *widget) {
  if (!widget)
    return;
  if (!find_live(s_focus_handles, widget)) {
    if (const uint32_t handle = weak_handle(widget))
      s_focus_handles.push_back(handle);
  }
  MonoObject *root = parent_of(widget);
  if (!root || find_live(s_root_handles, root))
    return;
  const uint32_t handle = weak_handle(root);
  if (!handle)
    return;
  s_root_handles.push_back(handle);
}

int bind_space_switcher_label(MonoObject *label, int preferred) {
  if (!label || !s_pui_widget_class || s_focus_handles.empty())
    return -1;
  if (const BoundLabel *known = find_live(s_bound_labels, label))
    return known->tab;
  bool used[2] = {false, false};
  for (const BoundLabel &entry : s_bound_labels)
    if (entry.tab >= kGamesTab && entry.tab <= kMediaTab)
      used[entry.tab] = true;
  int tab = preferred >= kGamesTab && preferred <= kMediaTab &&
                    !used[preferred]
                ? preferred
                : -1;
  if (tab < 0)
    tab = !used[kGamesTab] ? kGamesTab
          : !used[kMediaTab] ? kMediaTab
                             : -1;
  if (tab < 0)
    return -1;
  const uint32_t handle = weak_handle(label);
  if (!handle)
    return -1;
  s_bound_labels.push_back({handle, tab});
  return tab;
}

std::string space_switcher_ancestor(MonoObject *object) {
  for (unsigned depth = 0; object && depth < 20; ++depth) {
    if (find_live(s_root_handles, object))
      return kSharedFocusLayerId;
    if (derives_from(object, s_pui_widget_class) && s_get_test_id) {
      MonoString *managed_id = s_get_test_id(object);
      if (MonoText::ContainsAscii(managed_id, "switcher")) {
        const std::string test_id = Mono_to_String(managed_id);
        if (is_home_space_switcher(test_id))
          return test_id;
      }
    }
    MonoObject *parent = parent_of(object);
    if (!parent || parent == object)
      break;
    object = parent;
  }
  return {};
}

int localized_space_tab(const std::string &text) {
  static constexpr const char *kGamesLabels[] = {
      "Games", "Gry", "Spiele", "Jeux", "Juegos", "Giochi", "Jogos",
      "Игры", "ゲーム", "遊戲", "游戏", "게임", "Oyunlar", "الألعاب"};
  static constexpr const char *kMediaLabels[] = {
      "Media", "Multimedia", "Média", "Médias", "Medien", "Multimédia",
      "Мультимедиа", "メディア", "媒體", "媒体", "미디어", "Medya",
      "الوسائط"};
  for (const char *label : kGamesLabels)
    if (text == label)
      return kGamesTab;
  for (const char *label : kMediaLabels)
    if (text == label)
      return kMediaTab;
  return -1;
}

int dressed_space_tab(const std::string &text) {
  const std::string games_icon = HomeTabs::StockIcon(HomeTabs::StockTab::Games);
  const std::string media_icon = HomeTabs::StockIcon(HomeTabs::StockTab::Media);
  const auto tab_for = [&text](const std::string &icon, int tab) {
    if (icon.empty() || !text.starts_with(icon))
      return -1;
    size_t start = icon.size();
    while (start < text.size() && (text[start] == ' ' || text[start] == '\t'))
      ++start;
    return localized_space_tab(text.substr(start)) == tab ? tab : -1;
  };
  const int games = tab_for(games_icon, kGamesTab);
  return games >= 0 ? games : tab_for(media_icon, kMediaTab);
}

void remember_space_tab_label_layout(MonoObject *label) {
  if (!label || !s_pui_widget_class || find_live(s_label_layouts, label))
    return;
  const float x = Get_Property<float>(s_pui_widget_class, label, "X");
  const float width = Get_Property<float>(s_pui_widget_class, label, "Width");
  if (s_label_layouts.size() >= 4)
    return;
  if (const uint32_t handle = weak_handle(label))
    s_label_layouts.push_back({handle, x, width});
}

}

void RememberFocusLayer(MonoObject *widget, const std::string &test_id) {
  if (!is_home_space_switcher(test_id))
    return;
  remember_space_switcher_root(widget);
}

void RememberFocusPadding(MonoObject *settings, const std::string &test_id) {
  if (test_id != kSharedFocusLayerId || !settings || !s_focus_settings_class ||
      !mono_class_get_property_from_name ||
      !mono_class_get_property_from_name(s_focus_settings_class,
                                         "FocusImagePaddingLeft") ||
      !mono_class_get_property_from_name(s_focus_settings_class,
                                         "FocusImagePaddingRight") ||
      find_live(s_focus_paddings, settings))
    return;
  const uint32_t handle = weak_handle(settings);
  if (!handle)
    return;
  const int left = Get_Property<int>(s_focus_settings_class, settings,
                                     "FocusImagePaddingLeft");
  const int right = Get_Property<int>(s_focus_settings_class, settings,
                                      "FocusImagePaddingRight");
  s_focus_paddings.push_back({handle, left, right});
}

MonoString *Decorate(MonoObject *label, MonoString *text) {
  if (!label || !text)
    return text;
  const std::string original = Mono_to_String(text);
  const std::string games_icon = HomeTabs::StockIcon(HomeTabs::StockTab::Games);
  const std::string media_icon = HomeTabs::StockIcon(HomeTabs::StockTab::Media);
  if (original.empty() ||
      (!games_icon.empty() && original.starts_with(games_icon)) ||
      (!media_icon.empty() && original.starts_with(media_icon)))
    return text;

  const std::string test_id = space_switcher_ancestor(label);
  int tab = -1;
  if (test_id.find("space-switcher-game") != std::string::npos) {
    tab = kGamesTab;
  } else if (test_id.find("space-switcher-media") != std::string::npos) {
    tab = kMediaTab;
  } else if (test_id == kSharedFocusLayerId) {
    tab = bind_space_switcher_label(label, localized_space_tab(original));
  }
  if (tab < 0) {
    tab = localized_space_tab(original);
    if (tab < 0 || HomeTabsStore::IsTabName(original) ||
        !HomeTabs::IsHomeTabLabel(label))
      return text;
  }

  remember_space_tab_label_layout(label);
  const bool games = tab == kGamesTab;
  const std::string named = HomeTabs::TabLabelText(
      label, games ? HomeTabs::StockTab::Games : HomeTabs::StockTab::Media,
      original);
  const std::string &symbol = games ? games_icon : media_icon;
  if (named.empty() && symbol.empty())
    return text;
  const std::string caption =
      named.empty() ? HomeTabs::Caption(symbol, original) : named;
  MonoString *replacement = Root_Domain && mono_string_new
                                ? mono_string_new(Root_Domain, caption.c_str())
                                : nullptr;
  if (!replacement)
    return text;
  return replacement;
}

bool IsTabLabel(const std::string &text) {
  const int tab = localized_space_tab(text);
  if (tab < 0)
    return false;
  return !HomeTabs::StockIcon(tab == kGamesTab ? HomeTabs::StockTab::Games
                                               : HomeTabs::StockTab::Media)
              .empty();
}

void UpdateFocusBounds(MonoObject *label, const std::string &text) {
  if (!label || !s_pui_widget_class || !s_focus_settings_class ||
      s_label_layouts.empty() || s_focus_paddings.empty() ||
      dressed_space_tab(text) < 0 || !find_live(s_label_layouts, label))
    return;

  int extra_left = 0;
  int extra_right = 0;
  visit_live(s_label_layouts, [&](const TabLabelLayout &layout,
                                  MonoObject *target) {
    const float x = Get_Property<float>(s_pui_widget_class, target, "X");
    const float width =
        Get_Property<float>(s_pui_widget_class, target, "Width");
    const float stock_right = layout.stock_x + layout.stock_width;
    const float left_growth = std::clamp(layout.stock_x - x, 0.0f, 512.0f);
    const float right_growth =
        std::clamp(x + width - stock_right, 0.0f, 512.0f);
    extra_left = std::max(extra_left, static_cast<int>(std::ceil(left_growth)));
    extra_right =
        std::max(extra_right, static_cast<int>(std::ceil(right_growth)));
    return false;
  });

  visit_live(s_focus_paddings, [&](TabFocusPadding &padding,
                                   MonoObject *settings) {
    const int left = padding.stock_left + extra_left;
    const int right = padding.stock_right + extra_right;
    if (left != padding.applied_left || right != padding.applied_right) {
      Set_Property(s_focus_settings_class, settings, "FocusImagePaddingLeft",
                   left);
      Set_Property(s_focus_settings_class, settings, "FocusImagePaddingRight",
                   right);
      padding.applied_left = left;
      padding.applied_right = right;
    }
    return false;
  });
}

}
