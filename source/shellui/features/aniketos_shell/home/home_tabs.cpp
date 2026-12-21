#include "aniketos_shell/home/home_tabs.hpp"

#include "aniketos_shell/core/host_scene.hpp"
#include "aniketos_shell/home/home_rows.hpp"
#include "aniketos_shell/home/home_tabs_store.hpp"
#include "aniketos_shell/system_ui/system_dialogs.hpp"
#include "aniketos_ui/home_scene.hpp"
#include "aniketos_ui/mono_property_cache.hpp"
#include "aniketos_ui/mono_reflect.hpp"
#include "hooked_funcs.hpp"
#include "toolbox_i18n.hpp"
#include "x5guard/diag.hpp"
#include <aniketos/settings.hpp>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

extern aniketos::Settings g_settings;

namespace HomeTabs {
namespace {

namespace Reflect = AniketosUI::Reflect;

bool s_installed = false;
std::atomic<bool> s_ui_changed{false};
uint32_t s_switcher = 0;
int s_search_countdown = 0;

struct TabPanel {
  uint32_t handle = 0;
  std::string name;
  float stock_x = 0;
  float stock_width = 0;
  float written_x = -1;
  float written_width = -1;
};
std::vector<TabPanel> s_tab_panels;

MonoClass *s_label_class = nullptr;

struct TabLabel {
  uint32_t handle = 0;
  StockTab tab = StockTab::Games;
  int frames = 0;
};
std::vector<TabLabel> s_tab_labels;
constexpr size_t kMaxTabLabels = 16;
constexpr int kTabLabelFrames = 120;
std::vector<TabLabel> s_named_labels;
constexpr size_t kMaxNamedLabels = 8;
int s_panel_frames = 0;
std::string s_stock_names[2];
std::string s_captions[2];
std::string s_seen_names[2];
std::string s_seen_icons[2];
bool s_captions_stale = true;
bool s_fit_dirty = true;

std::mutex s_request_mutex;
int s_rename_request = -1;
int s_icon_request = -1;
int s_renaming = -1;
int s_icon_setting = -1;
uint64_t s_prompt_token = 0;

std::mutex s_names_mutex;
std::string s_tab_names[2];

MonoObject *get(MonoObject *object, const char *getter) {
  MonoObject *value = nullptr;
  return Reflect::Call(object, getter, 0, nullptr, &value) ? value : nullptr;
}

void set(MonoObject *object, const char *setter, void *value) {
  void *args[1] = {value};
  Reflect::Call(object, setter, 1, args);
}

void set_float(MonoObject *object, const char *setter, float value) {
  set(object, setter, &value);
}

std::string text_property(MonoObject *object, const char *getter) {
  return Mono_to_String(reinterpret_cast<MonoString *>(get(object, getter)));
}

MonoObject *find_switcher(MonoObject *widget, int depth, int &budget) {
  if (!widget || depth > 10 || budget-- <= 0)
    return nullptr;
  if (text_property(widget, "get_Name") == "space-switcher")
    return widget;
  MonoObject *child = get(widget, "get_FirstChild");
  for (int guard = 0; child && guard < 32; ++guard) {
    if (MonoObject *found = find_switcher(child, depth + 1, budget))
      return found;
    child = get(child, "get_NextSibling");
  }
  return nullptr;
}

bool find_tab_bar() {
  MonoObject *root = AniketosUI::HomeScene::Root();
  if (!root)
    return false;
  int budget = 300;
  MonoObject *switcher = find_switcher(root, 0, budget);
  if (!switcher)
    return false;
  Reflect::Hold(s_switcher, switcher);
  for (TabPanel &tab : s_tab_panels)
    Reflect::Release(tab.handle);
  s_tab_panels.clear();
  MonoObject *child = get(switcher, "get_FirstChild");
  for (int guard = 0; child && guard < 8; ++guard) {
    TabPanel panel;
    Reflect::Hold(panel.handle, child);
    panel.name = text_property(child, "get_Name");
    s_tab_panels.push_back(std::move(panel));
    child = get(child, "get_NextSibling");
  }
  return !s_tab_panels.empty();
}

int index_of(StockTab tab) { return tab == StockTab::Games ? 0 : 1; }

bool stock_tab_of(const std::string &panel_name, StockTab *tab) {
  if (panel_name == "space-switcher-game")
    *tab = StockTab::Games;
  else if (panel_name == "space-switcher-media")
    *tab = StockTab::Media;
  else
    return false;
  return true;
}

void fit_tab_panels(const std::string (&captions)[2]) {
  float shift = 0.0f;
  for (TabPanel &tab : s_tab_panels) {
    MonoObject *panel = Reflect::Target(tab.handle);
    if (!panel)
      continue;
    const float x = Reflect::FloatProperty(panel, "get_X");
    const float width = Reflect::FloatProperty(panel, "get_Width");
    if (std::fabs(x - tab.written_x) > 0.5f)
      tab.stock_x = x;
    if (std::fabs(width - tab.written_width) > 0.5f)
      tab.stock_width = width;
    MonoObject *label = get(panel, "get_FirstChild");
    const float label_x = Reflect::FloatProperty(label, "get_X");
    float label_width = Reflect::FloatProperty(label, "get_Width");
    const float text_width = Reflect::FloatProperty(label, "GetTextWidth");
    if (text_width > 8.0f)
      label_width = text_width;
    StockTab stock = StockTab::Games;
    const bool renamed = stock_tab_of(tab.name, &stock) &&
                         !captions[index_of(stock)].empty() &&
                         label_width > 8.0f;
    const float wanted_width =
        std::max(renamed ? 0.0f : tab.stock_width,
                 label_width + 2.0f * label_x);
    const float wanted_x = tab.stock_x + shift;
    if (std::fabs(x - wanted_x) > 0.5f)
      set_float(panel, "set_X", wanted_x);
    if (std::fabs(width - wanted_width) > 0.5f)
      set_float(panel, "set_Width", wanted_width);
    tab.written_x = wanted_x;
    tab.written_width = wanted_width;
    shift += wanted_width - tab.stock_width;
  }
}

std::string &name_setting(StockTab tab) {
  return tab == StockTab::Games ? g_settings.home_tab_games_name
                                : g_settings.home_tab_media_name;
}

std::string &icon_setting(StockTab tab) {
  return tab == StockTab::Games ? g_settings.home_tab_games_icon
                                : g_settings.home_tab_media_icon;
}

std::string caption_of(StockTab tab) {
  const std::string name = HomeTabsStore::CleanName(name_setting(tab));
  if (name.empty())
    return {};
  return Caption(StockIcon(tab), name);
}

bool is_label(MonoObject *object) {
  if (!s_label_class || !object)
    return false;
  for (MonoClass *klass = mono_object_get_class(object); klass;
       klass = mono_class_get_parent(klass))
    if (klass == s_label_class)
      return true;
  return false;
}

enum class Place { Unattached, Games, Media, Elsewhere };

Place place_of(MonoObject *label) {
  MonoObject *node = get(label, "get_Parent");
  for (int depth = 0; depth < 6; ++depth) {
    if (!node)
      return Place::Unattached;
    StockTab tab = StockTab::Games;
    const std::string name = text_property(node, "get_Name");
    if (stock_tab_of(name, &tab))
      return tab == StockTab::Games ? Place::Games : Place::Media;
    if (name.compare(0, 14, "space-switcher") == 0)
      return Place::Elsewhere;
    node = get(node, "get_Parent");
  }
  return Place::Elsewhere;
}

bool named_tab(MonoObject *label, StockTab *tab) {
  for (const TabLabel &entry : s_named_labels)
    if (Reflect::Target(entry.handle) == label) {
      *tab = entry.tab;
      return true;
    }
  return false;
}

void watch_label(std::vector<TabLabel> &labels, MonoObject *label,
                 StockTab tab) {
  TabLabel entry;
  Reflect::Hold(entry.handle, label);
  entry.tab = tab;
  if (entry.handle)
    labels.push_back(entry);
}

void remember_named(MonoObject *label, StockTab tab) {
  StockTab known = tab;
  if (named_tab(label, &known))
    return;
  for (size_t i = 0; i < s_named_labels.size();) {
    MonoObject *other = Reflect::Target(s_named_labels[i].handle);
    if (other && !AniketosUI::HomeScene::IsDisposed(other)) {
      ++i;
      continue;
    }
    Reflect::Release(s_named_labels[i].handle);
    s_named_labels.erase(s_named_labels.begin() + static_cast<long>(i));
  }
  if (s_named_labels.size() >= kMaxNamedLabels) {
    Reflect::Release(s_named_labels.front().handle);
    s_named_labels.erase(s_named_labels.begin());
  }
  watch_label(s_named_labels, label, tab);
}

void show_caption(MonoObject *label, StockTab tab,
                  const std::string &caption) {
  if (caption.empty())
    return;
  remember_named(label, tab);
  if (text_property(label, "get_Text") == caption)
    return;
  bool fit = true;
  set(label, "set_FitWidthToText", &fit);
  int32_t no_trimming = 0;
  set(label, "set_TextTrimming", &no_trimming);
  set(label, "set_Text", mono_string_new(mono_domain_get(), caption.c_str()));
  s_fit_dirty = true;
}

void name_tab_labels(const std::string (&captions)[2]) {
  for (size_t i = 0; i < s_tab_labels.size();) {
    TabLabel &entry = s_tab_labels[i];
    MonoObject *label = Reflect::Target(entry.handle);
    const Place place = label && !AniketosUI::HomeScene::IsDisposed(label)
                            ? place_of(label)
                            : Place::Elsewhere;
    if (place == Place::Unattached && ++entry.frames < kTabLabelFrames) {
      ++i;
      continue;
    }
    if (place == Place::Games || place == Place::Media) {
      const StockTab tab =
          place == Place::Games ? StockTab::Games : StockTab::Media;
      show_caption(label, tab, captions[index_of(tab)]);
    }
    Reflect::Release(entry.handle);
    s_tab_labels.erase(s_tab_labels.begin() + static_cast<long>(i));
  }
}

void name_tab_panels(const std::string (&captions)[2]) {
  for (const TabPanel &tab : s_tab_panels) {
    StockTab stock = StockTab::Games;
    if (!stock_tab_of(tab.name, &stock) || captions[index_of(stock)].empty())
      continue;
    MonoObject *panel = Reflect::Target(tab.handle);
    MonoObject *label = panel ? get(panel, "get_FirstChild") : nullptr;
    if (label && is_label(label))
      show_caption(label, stock, captions[index_of(stock)]);
  }
}

bool panels_moved() {
  for (const TabPanel &tab : s_tab_panels) {
    MonoObject *panel = Reflect::Target(tab.handle);
    if (!panel)
      continue;
    MonoClass *klass = mono_object_get_class(panel);
    if (std::fabs(AniketosUI::MonoPropertyCache::Get<float>(klass, panel, "X") -
                  tab.written_x) > 0.5f ||
        std::fabs(AniketosUI::MonoPropertyCache::Get<float>(klass, panel,
                                                            "Width") -
                  tab.written_width) > 0.5f)
      return true;
  }
  return false;
}

void open_rename_prompt(StockTab tab) {
  const std::string name = HomeTabsStore::CleanName(name_setting(tab));
  SystemDialogs::PromptOptions options;
  options.title = toolbox_i18n::tr(tab == StockTab::Games
                                       ? "home_tabs.rename_games_title"
                                       : "home_tabs.rename_media_title");
  options.message = toolbox_i18n::tr("home_tabs.name_message");
  options.text = name;
  options.positive = toolbox_i18n::tr("home_tabs.save");
  options.negative = toolbox_i18n::tr("home_tabs.cancel");
  std::string failure;
  if (!SystemDialogs::ShowPrompt(options, &failure, nullptr, &s_prompt_token))
    return;
  s_renaming = index_of(tab);
}

void rename_stock(StockTab tab, const std::string &typed) {
  std::string name = HomeTabsStore::CleanName(typed);
  if (name == s_stock_names[index_of(tab)])
    name.clear();
  std::string &setting = name_setting(tab);
  if (name == HomeTabsStore::CleanName(setting))
    return;
  setting = name;
  SaveSettings();
  s_ui_changed = true;
  shellui_request_home_reload();
}

void remember_tab_names() {
  for (const StockTab tab : {StockTab::Games, StockTab::Media}) {
    std::string name = HomeTabsStore::CleanName(name_setting(tab));
    if (name.empty())
      name = s_stock_names[index_of(tab)];
    std::lock_guard<std::mutex> lock(s_names_mutex);
    if (s_tab_names[index_of(tab)] != name)
      s_tab_names[index_of(tab)] = std::move(name);
  }
}

std::string default_icon(StockTab tab) {
  return tab == StockTab::Games ? HomeTabsStore::kDefaultGamesIcon
                                : HomeTabsStore::kDefaultMediaIcon;
}

void open_icon_prompt(StockTab tab) {
  SystemDialogs::PromptOptions options;
  options.title = toolbox_i18n::tr("home_tabs.icon_title");
  options.message = toolbox_i18n::tr("home_tabs.icon_message");
  options.text = StockIcon(tab);
  options.positive = toolbox_i18n::tr("home_tabs.save");
  options.negative = toolbox_i18n::tr("home_tabs.cancel");
  std::string failure;
  if (!SystemDialogs::ShowPrompt(options, &failure, nullptr, &s_prompt_token))
    return;
  s_icon_setting = index_of(tab);
}

bool set_stock_icon(StockTab tab, const std::string &typed) {
  std::string glyph;
  const HomeTabsStore::IconText result =
      HomeTabsStore::ParseIconText(typed, &glyph);
  if (result == HomeTabsStore::IconText::Invalid)
    return false;
  if (result == HomeTabsStore::IconText::Empty)
    glyph = default_icon(tab);
  std::string &setting = icon_setting(tab);
  if (glyph == setting)
    return true;
  setting = glyph;
  SaveSettings();
  s_ui_changed = true;
  shellui_request_home_reload();
  return true;
}

void finish_rename(bool confirmed, const std::string &typed) {
  const StockTab tab = s_renaming == 0 ? StockTab::Games : StockTab::Media;
  s_renaming = -1;
  if (confirmed)
    rename_stock(tab, typed);
}

void finish_icon(bool confirmed, const std::string &typed) {
  const StockTab tab = s_icon_setting == 0 ? StockTab::Games : StockTab::Media;
  s_icon_setting = -1;
  if (confirmed && !set_stock_icon(tab, typed))
    notify("%s", toolbox_i18n::tr("home_tabs.icon_invalid"));
}

void rename_tick() {
  int rename = -1;
  int icon = -1;
  {
    std::lock_guard<std::mutex> lock(s_request_mutex);
    std::swap(rename, s_rename_request);
    std::swap(icon, s_icon_request);
  }
  if (rename >= 0) {
    s_renaming = -1;
    s_icon_setting = -1;
    open_rename_prompt(rename == 0 ? StockTab::Games : StockTab::Media);
    return;
  }
  if (icon >= 0) {
    s_renaming = -1;
    s_icon_setting = -1;
    open_icon_prompt(icon == 0 ? StockTab::Games : StockTab::Media);
    return;
  }
  if (s_renaming >= 0) {
    bool confirmed = false;
    std::string typed;
    if (SystemDialogs::PollPrompt(s_prompt_token, &confirmed, &typed))
      finish_rename(confirmed, typed);
  } else if (s_icon_setting >= 0) {
    bool confirmed = false;
    std::string typed;
    if (SystemDialogs::PollPrompt(s_prompt_token, &confirmed, &typed))
      finish_icon(confirmed, typed);
  }
}

bool is_under(MonoObject *node, MonoObject *ancestor) {
  for (; node; node = get(node, "get_Parent"))
    if (node == ancestor)
      return true;
  return false;
}

}

bool ConsumeUiChange() { return s_ui_changed.exchange(false); }

bool Ready() {
  return s_switcher != 0 && Reflect::Target(s_switcher) != nullptr;
}

std::string StockIcon(StockTab tab) {
  const std::string fallback = default_icon(tab);
  return HomeTabsStore::SanitizeIcon(icon_setting(tab), fallback.c_str());
}

std::string Caption(const std::string &icon, const std::string &name) {
  if (icon.empty())
    return name;
  return icon + " " + name;
}

void Install(MonoImage *pui) {
  X5Guard::Diag::Scope scope("HomeTabs");
  if (s_installed)
    return;
  if (!pui) {
    X5Guard::Diag::FeatureOff("HomeTabs", "Sce.PlayStation.PUI image missing");
    return;
  }
  s_installed = true;
  s_label_class = mono_class_from_name(pui, "Sce.PlayStation.PUI.UI3", "Label");
  X5Guard::Diag::Note(X5Guard::Diag::Kind::Class, "Sce.PlayStation.PUI.UI3.Label",
                      s_label_class != nullptr);
  HomeRows::Install();
}

std::string TabLabelText(MonoObject *label, StockTab tab,
                         const std::string &stock) {
  if (!label)
    return {};
  if (s_stock_names[index_of(tab)] != stock) {
    s_stock_names[index_of(tab)] = stock;
    s_captions_stale = true;
  }
  StockTab named = tab;
  if (named_tab(label, &named))
    return caption_of(named);
  if (caption_of(tab).empty() || s_tab_labels.size() >= kMaxTabLabels)
    return {};
  for (const TabLabel &entry : s_tab_labels)
    if (Reflect::Target(entry.handle) == label)
      return {};
  watch_label(s_tab_labels, label, tab);
  return {};
}

void ScriptCaption(StockTab tab, std::string *name, std::string *icon) {
  *name = caption_of(tab);
  *icon = StockIcon(tab);
}

std::string TabName(StockTab tab) {
  {
    std::lock_guard<std::mutex> lock(s_names_mutex);
    if (!s_tab_names[index_of(tab)].empty())
      return s_tab_names[index_of(tab)];
  }
  return toolbox_i18n::tr(tab == StockTab::Games ? "home_tabs.games"
                                                 : "home_tabs.media");
}

void RenameStock(StockTab tab, const std::string &name) {
  rename_stock(tab, name);
}

bool SetStockIcon(StockTab tab, const std::string &icon) {
  return set_stock_icon(tab, icon);
}

void ClearStockIcon(StockTab tab) {
  std::string &setting = icon_setting(tab);
  if (setting.empty())
    return;
  setting.clear();
  SaveSettings();
  s_ui_changed = true;
  shellui_request_home_reload();
}

void ResetStockTab(StockTab tab) {
  name_setting(tab).clear();
  icon_setting(tab) = default_icon(tab);
  SaveSettings();
  s_ui_changed = true;
  shellui_request_home_reload();
}

void RequestRename(StockTab tab) {
  std::lock_guard<std::mutex> lock(s_request_mutex);
  s_rename_request = index_of(tab);
}

void RequestIcon(StockTab tab) {
  std::lock_guard<std::mutex> lock(s_request_mutex);
  s_icon_request = index_of(tab);
}

void RestoreDefaults() {
  const bool custom_tab_icons = HomeTabsStore::RestoreIcons();
  const bool named = !g_settings.home_tab_games_name.empty() ||
                     !g_settings.home_tab_media_name.empty();
  const bool custom_stock_icons =
      g_settings.home_tab_games_icon != HomeTabsStore::kDefaultGamesIcon ||
      g_settings.home_tab_media_icon != HomeTabsStore::kDefaultMediaIcon;
  const bool stock_restored = HomeTabsStore::RestoreStockTabs();
  notify("%s", toolbox_i18n::tr("home_tabs.names_restored"));
  if (!named && !custom_stock_icons) {
    if (custom_tab_icons || stock_restored)
      shellui_request_home_reload();
    return;
  }
  g_settings.home_tab_games_name.clear();
  g_settings.home_tab_media_name.clear();
  g_settings.home_tab_games_icon = HomeTabsStore::kDefaultGamesIcon;
  g_settings.home_tab_media_icon = HomeTabsStore::kDefaultMediaIcon;
  SaveSettings();
  s_ui_changed = true;
  shellui_request_home_reload();
}

bool IsHomeTabLabel(MonoObject *label) {
  if (!label)
    return false;
  MonoObject *home = AniketosUI::HomeScene::Root();
  if (!home || AniketosUI::HomeScene::IsDisposed(home))
    return false;
  if (!is_under(label, home))
    return false;
  MonoObject *switcher = Reflect::Target(s_switcher);
  if (switcher && !AniketosUI::HomeScene::IsDisposed(switcher)) {
    if (is_under(label, switcher))
      return true;
    for (const TabPanel &tab : s_tab_panels) {
      MonoObject *panel = Reflect::Target(tab.handle);
      if (panel && get(panel, "get_FirstChild") == label)
        return true;
    }
    return false;
  }
  return true;
}

void Tick() {
  if (!s_installed)
    return;
  rename_tick();
  const std::string games_icon = StockIcon(StockTab::Games);
  const std::string media_icon = StockIcon(StockTab::Media);
  if (s_captions_stale ||
      s_seen_names[0] != g_settings.home_tab_games_name ||
      s_seen_names[1] != g_settings.home_tab_media_name ||
      s_seen_icons[0] != games_icon || s_seen_icons[1] != media_icon) {
    s_captions_stale = false;
    s_seen_names[0] = g_settings.home_tab_games_name;
    s_seen_names[1] = g_settings.home_tab_media_name;
    s_seen_icons[0] = games_icon;
    s_seen_icons[1] = media_icon;
    s_captions[0] = caption_of(StockTab::Games);
    s_captions[1] = caption_of(StockTab::Media);
    s_fit_dirty = true;
    remember_tab_names();
  }
  if (AniketosShell::CurrentFocusLayer() == AniketosShell::FocusLayer::Game)
    return;
  name_tab_labels(s_captions);
  MonoObject *switcher = Reflect::Target(s_switcher);
  if (!switcher || AniketosUI::HomeScene::IsDisposed(switcher)) {
    if (--s_search_countdown > 0)
      return;
    s_search_countdown = 90;
    if (!find_tab_bar())
      return;
    s_fit_dirty = true;
  }
  const bool slow = --s_panel_frames <= 0;
  if (slow) {
    s_panel_frames = 30;
    name_tab_panels(s_captions);
  }
  if (slow || s_fit_dirty || panels_moved()) {
    s_fit_dirty = false;
    fit_tab_panels(s_captions);
  }
}

}
