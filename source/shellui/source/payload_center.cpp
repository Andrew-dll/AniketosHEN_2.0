#include "payload_center.hpp"

#include "aniketos_shell/core/host_scene.hpp"
#include "aniketos_shell/home/control_center_entry.hpp"
#include "aniketos_shell/system_ui/popup_menu.hpp"
#include "aniketos_shell/system_ui/system_dialogs.hpp"
#include "aniketos_ui/monotonic_clock.hpp"
#include "hooked_funcs.hpp"
#include "payload_progress.hpp"
#include "settings_page_refresh.hpp"
#include "shellui_payload_state.hpp"
#include "shellui_payloads.hpp"
#include "shellui_state.hpp"
#include "toolbox_i18n.hpp"
#include "toolbox_navigation.hpp"

#include <aniketos/distribution.h>
#include <aniketos/ipc_client.hpp>
#include <aniketos/payload_catalog.hpp>
#include <aniketos/payload_catalog_policy.hpp>
#include <aniketos/payload_identity.h>
#include <aniketos/payload_sources_json.hpp>

#include <onion_cjson.hpp>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <dirent.h>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <utility>
#include <vector>

namespace aniketos::shellui::payload_center {
namespace {

constexpr const char *kSourcesUser =
    ANIKETOS_DIST_USER_DATA_ROOT "/payload_center/sources.json";
constexpr const char *kSourcesData =
    ANIKETOS_DIST_DATA_ROOT "/payload_center/sources.json";
constexpr const char *kCacheUser =
    ANIKETOS_DIST_USER_DATA_ROOT "/payload_center/cache";
constexpr const char *kCacheData = ANIKETOS_DIST_DATA_ROOT "/payload_center/cache";
constexpr const char *kPayloadUser = ANIKETOS_DIST_USER_DATA_ROOT "/payloads";
constexpr const char *kPayloadData = ANIKETOS_DIST_DATA_ROOT "/payloads";
constexpr const char *kAutostartPageId = "id_pldc_autostart";
constexpr uint64_t kOpenPageTimeoutMs = 8000;

struct Installed {
  std::string path;
  std::string identity;
  std::string match_key;
  std::string name;
  std::string version;
  std::string last_update;
  std::string icon_key;
  bool autostart = false;
};

enum class PromptKind { None, AddSource, Search };

std::vector<Entry> s_entries;
std::map<std::string, Installed> s_installed;
aniketos::payload_catalog::SourcesFile s_sources;
uint64_t s_reload_stamp = 0;
bool s_reload_stamp_valid = false;
uint64_t s_prompt_token = 0;
bool s_prompt_pending = false;
PromptKind s_prompt_kind = PromptKind::None;
MonoObject *s_installed_page = nullptr;
MonoObject *s_refresh_page = nullptr;
std::string s_refresh_focus;
MonoObject *s_autostart_page = nullptr;
bool s_autostart_front = false;
std::string s_autostart_focus_row;
bool s_options_requested = false;
std::string s_options_id;
std::mutex s_pending_mu;
bool s_pending_reload = false;
std::string s_pending_post_identity;
std::string s_pending_post_name;
std::string s_post_identity;
std::string s_post_name;
bool s_pending_navigate_installed = false;
uint64_t s_open_page_ms = 0;
bool s_open_page_seen = false;
bool s_open_page_search = false;
std::string s_open_page;

std::string alias_data(std::string_view path) {
  if (!path.starts_with(ANIKETOS_DIST_DATA_ROOT))
    return std::string(path);
  return std::string(ANIKETOS_DIST_USER_DATA_ROOT) +
         std::string(path.substr(std::strlen(ANIKETOS_DIST_DATA_ROOT)));
}

bool read_text(const std::string &path, std::string *out, std::size_t maximum) {
  const std::string alias = alias_data(path);
  FILE *file = std::fopen(path.c_str(), "rb");
  if (!file && alias != path)
    file = std::fopen(alias.c_str(), "rb");
  if (!file)
    return false;
  struct stat st {};
  if (fstat(fileno(file), &st) != 0 || st.st_size < 0 ||
      static_cast<std::size_t>(st.st_size) > maximum) {
    std::fclose(file);
    return false;
  }
  out->assign(static_cast<std::size_t>(st.st_size), '\0');
  const std::size_t read_bytes =
      out->empty() ? 0 : std::fread(out->data(), 1, out->size(), file);
  std::fclose(file);
  return read_bytes == out->size();
}

long long mtime_of(const std::string &path) {
  const std::string alias = alias_data(path);
  struct stat st {};
  if (stat(path.c_str(), &st) == 0)
    return static_cast<long long>(st.st_mtime);
  if (alias != path && stat(alias.c_str(), &st) == 0)
    return static_cast<long long>(st.st_mtime);
  return 0;
}

uint64_t stamp_of(const std::string &path) {
  const std::string alias = alias_data(path);
  struct stat st {};
  if (stat(path.c_str(), &st) != 0 &&
      (alias == path || stat(alias.c_str(), &st) != 0))
    return 0;
#if defined(__APPLE__)
  const uint64_t nsec = static_cast<uint64_t>(st.st_mtimespec.tv_nsec);
#else
  const uint64_t nsec = static_cast<uint64_t>(st.st_mtim.tv_nsec);
#endif
  return (static_cast<uint64_t>(st.st_mtime) << 32) | (nsec & 0xffffffffu);
}

std::string json_string(const cJSON *root, const char *key) {
  const cJSON *value = cJSON_GetObjectItemCaseSensitive(root, key);
  return cJSON_IsString(value) && value->valuestring ? value->valuestring : "";
}

void load_sources() {
  aniketos::payload_catalog::SourcesFile loaded;
  if (aniketos::payload_catalog::load_sources_file(kSourcesUser, &loaded) ||
      aniketos::payload_catalog::load_sources_file(kSourcesData, &loaded)) {
    s_sources = std::move(loaded);
    return;
  }
  s_sources = aniketos::payload_catalog::default_sources();
}

bool save_sources() {
  return aniketos::payload_catalog::save_sources_file(kSourcesUser, s_sources) ||
         aniketos::payload_catalog::save_sources_file(kSourcesData, s_sources);
}

std::string cache_catalog_path(
    const aniketos::payload_catalog::Source &source) {
  return std::string(kCacheData) + "/catalog-" +
         aniketos::payload_catalog::source_hash8(source.url) + ".json";
}

void scan_payloads() {
  s_installed.clear();
  const std::string directories[] = {kPayloadUser, kPayloadData};
  for (const std::string &directory : directories) {
    DIR *dir = opendir(directory.c_str());
    if (!dir)
      continue;
    struct dirent *entry = nullptr;
    while ((entry = readdir(dir)) != nullptr) {
      const std::size_t length = std::strlen(entry->d_name);
      if (length < 5 || std::strcmp(entry->d_name + length - 4, ".elf") != 0)
        continue;
      const std::string path = directory + "/" + entry->d_name;
      char identity[ANIKETOS_PAYLOAD_IDENTITY_SIZE] = {};
      if (!aniketos_payload_identity_from_path(path.c_str(), identity,
                                               sizeof(identity))) {
        continue;
      }
      Installed installed;
      installed.path = path;
      installed.identity = identity;
      installed.autostart = access((path + ".auto_start").c_str(), F_OK) == 0;
      std::string raw;
      if (read_text(path + ".meta.json", &raw, 128 * 1024)) {
        cJSON *root = cJSON_Parse(raw.c_str());
        if (root) {
          installed.match_key = json_string(root, "match_key");
          installed.name = json_string(root, "name");
          installed.version = json_string(root, "item_version");
          if (installed.version.empty())
            installed.version = json_string(root, "version");
          installed.last_update = json_string(root, "last_update");
          installed.icon_key = json_string(root, "icon_key");
          cJSON_Delete(root);
        }
      }
      if (!installed.match_key.empty())
        s_installed[installed.match_key] = std::move(installed);
    }
    closedir(dir);
  }
}

bool load_catalog(const aniketos::payload_catalog::Source &source,
                  aniketos::payload_catalog::Catalog *catalog) {
  std::string body;
  if (!read_text(cache_catalog_path(source), &body,
                 aniketos::payload_catalog::kMaxCatalogBytes)) {
    return false;
  }
  const auto parsed = aniketos::payload_catalog::parse_catalog(body);
  if (!parsed.ok)
    return false;
  *catalog = parsed.catalog;
  return true;
}

std::string selection_for(const aniketos::payload_catalog::Source &source,
                          const aniketos::payload_catalog::Item &item) {
  return aniketos::payload_catalog::source_hash8(source.url) + "|" + item.id;
}

void rebuild() {
  s_entries.clear();
  for (const auto &source : s_sources.sources) {
    aniketos::payload_catalog::Catalog catalog;
    if (!load_catalog(source, &catalog))
      continue;
    for (const auto &item : catalog.items) {
      Entry entry;
      entry.item = item;
      entry.source_id = aniketos::payload_catalog::source_hash8(source.url);
      entry.source_name = source.name;
      entry.source_url = source.url;
      entry.selection = selection_for(source, item);
      const std::string match_key =
          aniketos::payload_catalog::item_match_key(item, source.url);
      const auto found = s_installed.find(match_key);
      if (found != s_installed.end()) {
        entry.installed = true;
        entry.autostart = found->second.autostart;
        entry.installed_path = found->second.path;
        entry.identity = found->second.identity;
        entry.installed_version = found->second.version;
        entry.icon_key = found->second.icon_key;
        entry.update_available =
            !item.version.empty() && !found->second.version.empty() &&
            aniketos::payload_catalog::compare_versions(
                item.version, item.last_update, found->second.version,
                found->second.last_update) > 0;
      }
      s_entries.push_back(std::move(entry));
    }
  }
  g_ui.pldc_items.clear();
  for (const auto &entry : s_entries)
    g_ui.pldc_items.push_back(entry.item);
}

std::string state_from_reply(const std::string &reply, int *task_id) {
  onion_cjson::Root root(reply);
  if (!root)
    return {};
  if (task_id)
    *task_id = onion_cjson::int_item(root.get(), "task_id", 0);
  return onion_cjson::string_item(root.get(), "state", "");
}

bool query_matches(const Entry &entry) {
  if (g_ui.pldc_query.empty())
    return true;
  const std::string query =
      aniketos::payload_catalog::ascii_lower(g_ui.pldc_query);
  const std::string haystack = aniketos::payload_catalog::ascii_lower(
      entry.item.name + " " + entry.item.description + " " +
      entry.item.category);
  return haystack.find(query) != std::string::npos;
}

uint64_t reload_stamp() {
  uint64_t stamp = 14695981039346656037ull;
  const auto mix = [&stamp](uint64_t value) {
    stamp ^= value;
    stamp *= 1099511628211ull;
  };
  mix(stamp_of(kSourcesUser));
  mix(stamp_of(kSourcesData));
  mix(stamp_of(kPayloadUser));
  mix(stamp_of(kPayloadData));
  for (const auto &source : s_sources.sources)
    mix(stamp_of(cache_catalog_path(source)));
  return stamp;
}

}

bool entry_matches_query(const Entry &entry) { return query_matches(entry); }

void reload(bool force) {
  const uint64_t stamp = reload_stamp();
  if (!force && s_reload_stamp_valid && stamp == s_reload_stamp &&
      !s_entries.empty())
    return;
  load_sources();
  scan_payloads();
  rebuild();
  s_reload_stamp = reload_stamp();
  s_reload_stamp_valid = true;
}

namespace {

std::string autostart_focused_row() {
  if (!s_autostart_page)
    return {};
  constexpr std::string_view kRowPrefix = "id_pldc_move_";
  const std::string focus =
      aniketos::shellui::settings::focused(s_autostart_page);
  return focus.starts_with(kRowPrefix) ? focus.substr(kRowPrefix.size())
                                       : std::string{};
}

}

void Tick() {
  bool force_reload = false;
  {
    std::lock_guard<std::mutex> lock(s_pending_mu);
    force_reload = s_pending_reload;
    s_pending_reload = false;
  }
  if (force_reload)
    reload(true);

  if (s_refresh_page) {
    MonoObject *page = s_refresh_page;
    s_refresh_page = nullptr;
    aniketos::shellui::settings::refresh(page, s_refresh_focus);
  }

  if (s_options_requested && s_options_id.empty() && s_autostart_page &&
      !s_autostart_focus_row.empty())
    s_options_id = s_autostart_focus_row;
  if (s_options_requested && !toolbox_is_stack_under_transition()) {
    s_options_requested = false;
    std::string id = std::move(s_options_id);
    if (id.empty() && s_autostart_page)
      id = autostart_focused_row();
    if (!id.empty() && !SystemDialogs::PopupMenuOpen())
      (void)open_autostart_options(id);
  }
  if (s_autostart_front)
    s_autostart_focus_row = autostart_focused_row();
  else
    s_autostart_focus_row.clear();
  tick_autostart_options();

  if (s_open_page_ms) {
    const uint64_t now = AniketosUI::MonotonicMs();
    if (now - s_open_page_ms > kOpenPageTimeoutMs) {
      s_open_page_ms = 0;
    } else if (s_open_page_seen && !toolbox_is_stack_under_transition()) {
      s_open_page_ms = 0;
      if (!toolbox_push_resource(s_open_page.c_str()))
        notify("notify.payload_center.navigation_failed");
      else if (s_open_page_search)
        request_search();
    }
  }

  if (s_pending_navigate_installed &&
      g_ui.active_page != toolbox::Page::PayloadPostInstall &&
      !toolbox_is_stack_under_transition()) {
    s_pending_navigate_installed = false;
    if (!toolbox_push_resource("payloads.xml"))
      notify("notify.payload_center.navigation_failed");
  }

  bool show_post_install = false;
  if (!toolbox_is_stack_under_transition() &&
      g_ui.active_page != toolbox::Page::PayloadProgress &&
      g_ui.active_page != toolbox::Page::PayloadPostInstall) {
    std::lock_guard<std::mutex> lock(s_pending_mu);
    if (!s_pending_post_identity.empty()) {
      s_post_identity = std::move(s_pending_post_identity);
      s_post_name = std::move(s_pending_post_name);
      s_pending_post_identity.clear();
      s_pending_post_name.clear();
      show_post_install = true;
    }
  }
  if (show_post_install) {
    if (!toolbox_push_resource("pldc_post_install.xml")) {
      notify("notify.payload_center.navigation_failed");
      clear_post_install_page();
    }
  }

  if (!s_prompt_pending)
    return;
  bool confirmed = false;
  std::string typed;
  if (!SystemDialogs::PollPrompt(s_prompt_token, &confirmed, &typed))
    return;
  s_prompt_pending = false;
  const PromptKind kind = s_prompt_kind;
  s_prompt_kind = PromptKind::None;
  if (!confirmed)
    return;
  if (kind == PromptKind::AddSource) {
    std::string error;
    const auto previous = s_sources;
    if (!aniketos::payload_catalog::add_source(&s_sources, typed, typed,
                                               &error)) {
      notify("notify.payload_center.bad_source");
      return;
    }
    if (!save_sources()) {
      s_sources = previous;
      notify("notify.payload_center.save_failed");
      return;
    }
    reload(true);
    notify("notify.payload_center.source_added");
    aniketos::shellui::settings::refresh_shown();
  } else if (kind == PromptKind::Search) {
    g_ui.pldc_query = aniketos::payload_catalog::trim(typed);
    if (!toolbox_push_resource("pldc_browse.xml"))
      notify("notify.payload_center.navigation_failed");
  }
}

const std::vector<Entry> &entries() { return s_entries; }

int updates_available() {
  std::set<std::string> identities;
  for (const auto &entry : s_entries)
    if (entry.update_available && !entry.identity.empty())
      identities.insert(entry.identity);
  return static_cast<int>(identities.size());
}

std::vector<const Entry *> visible_entries() {
  std::vector<const Entry *> out;
  for (const auto &entry : s_entries)
    if (entry_matches_query(entry))
      out.push_back(&entry);
  return out;
}

bool select_visible_index(std::size_t index) {
  const auto visible = visible_entries();
  if (index >= visible.size())
    return false;
  g_ui.active_pldc_item = visible[index]->selection;
  return true;
}

const std::vector<aniketos::payload_catalog::Source> &sources() {
  return s_sources.sources;
}

const Entry *find_entry(std::string_view selection) {
  for (const auto &entry : s_entries)
    if (entry.selection == selection)
      return &entry;
  return nullptr;
}

const Entry *find_installed_identity(std::string_view identity) {
  const Entry *fallback = nullptr;
  for (const auto &entry : s_entries) {
    if (!entry.installed || entry.identity != identity)
      continue;
    if (entry.update_available)
      return &entry;
    if (!fallback)
      fallback = &entry;
  }
  return fallback;
}

std::string installed_identity(std::string_view selection) {
  const Entry *entry = find_entry(selection);
  return entry && entry->installed ? entry->identity : std::string{};
}

bool start_install(const Entry &entry, bool replace) {
  std::string reply;
  if (!IPC_Client::getInstance(true).InstallPayload(
          entry.source_id, entry.item.id, replace, reply)) {
    notify("notify.payload_center.install_failed");
    return false;
  }
  int task_id = 0;
  const std::string state = state_from_reply(reply, &task_id);
  if (state == "started" || state == "already_running") {
    show_progress(static_cast<uint32_t>(task_id));
    return true;
  }
  notify("notify.payload_center.busy");
  return false;
}

bool start_update_for_path(const std::string &payload_path) {
  reload(false);
  std::string raw;
  if (!read_text(payload_path + ".meta.json", &raw, 128 * 1024))
    return false;
  cJSON *root = cJSON_Parse(raw.c_str());
  if (!root)
    return false;
  const std::string item_id = json_string(root, "id");
  const std::string source_url = json_string(root, "source_url");
  cJSON_Delete(root);
  if (item_id.empty())
    return false;
  for (const auto &entry : s_entries)
    if (entry.item.id == item_id && entry.source_url == source_url)
      return start_install(entry, true);
  return false;
}

bool remove_installed(const std::string &identity, std::string name) {
  for (const auto &payload : shellui_scan_payloads()) {
    if (payload.id != identity)
      continue;
    if (shellui_payload_is_running(payload.tid.c_str()))
      (void)shellui_payload_stop(payload);
    break;
  }
  std::string reply;
  if (!IPC_Client::getInstance(true).RemovePayload(identity, reply))
    return false;
  if (name.empty())
    name = identity;
  notify("notify.payload_center.removed", name.c_str());
  reload(true);
  return true;
}

bool start_refresh() {
  std::string reply;
  if (!IPC_Client::getInstance(true).RefreshPayloadCatalog("", reply)) {
    notify("notify.payload_center.refresh_failed");
    return false;
  }
  const std::string state = state_from_reply(reply, nullptr);
  if (state == "started")
    return true;
  notify(state == "already_running" ? "notify.payload_center.refresh_busy"
                                     : "notify.payload_center.busy");
  return false;
}

void show_progress(uint32_t task_id) {
  ::payload_progress_show(task_id);
  if (!::payload_progress_open_page())
    notify("notify.payload_center.navigation_failed");
}

void request_prompt(SystemDialogs::PromptOptions options, PromptKind kind) {
  MonoObject *scene = SystemDialogs::FocusedScene();
  if (!scene || SystemDialogs::PromptOpen()) {
    notify("notify.payload_center.prompt_failed");
    return;
  }
  s_prompt_pending = false;
  s_prompt_kind = PromptKind::None;
  s_prompt_token = 0;
  if (!SystemDialogs::ShowPrompt(options, nullptr, scene, &s_prompt_token)) {
    notify("notify.payload_center.prompt_failed");
    return;
  }
  s_prompt_kind = kind;
  s_prompt_pending = true;
}

void request_add_source() {
  SystemDialogs::PromptOptions options;
  options.title = toolbox_i18n::tr("payload_center.add_source");
  options.message = toolbox_i18n::tr("payload_center.add_source.message");
  options.positive = toolbox_i18n::tr("pkg.msg.ok");
  options.negative = toolbox_i18n::tr("pkg.msg.cancel");
  request_prompt(std::move(options), PromptKind::AddSource);
}

void request_search() {
  SystemDialogs::PromptOptions options;
  options.title = toolbox_i18n::tr("payload_center.search");
  options.message = toolbox_i18n::tr("payload_center.search.message");
  options.text = g_ui.pldc_query;
  options.positive = toolbox_i18n::tr("pkg.msg.ok");
  options.negative = toolbox_i18n::tr("pkg.msg.cancel");
  request_prompt(std::move(options), PromptKind::Search);
}

void bind_installed_page(MonoObject *page) { s_installed_page = page; }

void release_installed_page(MonoObject *page) {
  if (s_installed_page == page)
    s_installed_page = nullptr;
}

void request_page_refresh(MonoObject *page, std::string focus) {
  s_refresh_page = page;
  s_refresh_focus = std::move(focus);
}

void bind_autostart_page(MonoObject *page) {
  if (!page || page == s_autostart_page ||
      aniketos::shellui::settings::page_id(page) != kAutostartPageId) {
    return;
  }
  s_autostart_page = page;
  s_autostart_front = true;
}

void note_page_activated(MonoObject *page) {
  if (s_open_page_ms && page)
    s_open_page_seen = true;
  const bool autostart =
      page && aniketos::shellui::settings::page_id(page) == kAutostartPageId;
  if (autostart)
    s_autostart_page = page;
  s_autostart_front = autostart;
  if (!autostart)
    g_ui.pldc_held.clear();
}

void release_autostart_page(MonoObject *page) {
  if (!page || s_autostart_page != page)
    return;
  s_autostart_page = nullptr;
  s_autostart_front = false;
  g_ui.pldc_held.clear();
}

bool autostart_in_front() {
  if (!s_autostart_page || !s_autostart_front)
    return false;
  const AniketosShell::FocusLayer layer = AniketosShell::CurrentFocusLayer();
  return layer != AniketosShell::FocusLayer::TopMenu &&
         layer != AniketosShell::FocusLayer::Game &&
         !ControlCenterEntry::Visible();
}

void request_autostart_refresh(std::string focus) {
  if (s_autostart_page)
    request_page_refresh(s_autostart_page, std::move(focus));
}

void request_autostart_options(std::string id) {
  s_options_requested = true;
  s_options_id = std::move(id);
}

bool refresh_installed_page() {
  reload(true);
  g_ui.payloads_list = shellui_scan_payloads();
  if (!s_installed_page)
    return false;
  aniketos::shellui::settings::refresh(s_installed_page);
  return true;
}

void request_post_install(std::string identity, std::string name) {
  if (identity.empty())
    return;
  std::lock_guard<std::mutex> lock(s_pending_mu);
  if (!s_pending_post_identity.empty() || !s_post_identity.empty())
    return;
  s_pending_reload = true;
  s_pending_post_identity = std::move(identity);
  s_pending_post_name = std::move(name);
}

std::string post_install_identity() {
  std::lock_guard<std::mutex> lock(s_pending_mu);
  return s_post_identity;
}

std::string post_install_name() {
  std::lock_guard<std::mutex> lock(s_pending_mu);
  return s_post_name;
}

bool post_install_autostart_enabled() {
  const std::string identity = post_install_identity();
  if (identity.empty())
    return false;
  for (const auto &entry : shellui_scan_payloads()) {
    if (entry.id == identity)
      return access((entry.shellui_path + ".auto_start").c_str(), F_OK) == 0;
  }
  return false;
}

void request_navigate_installed() { s_pending_navigate_installed = true; }

void request_open_page(std::string resource, bool search) {
  s_open_page = std::move(resource);
  s_open_page_ms = AniketosUI::MonotonicMs();
  s_open_page_seen = false;
  s_open_page_search = search;
}

void clear_post_install_page() {
  std::lock_guard<std::mutex> lock(s_pending_mu);
  s_post_identity.clear();
  s_post_name.clear();
}

bool remove_source(std::string_view source_id) {
  for (const auto &source : s_sources.sources) {
    if (source.builtin)
      continue;
    if (source.url == source_id ||
        aniketos::payload_catalog::source_hash8(source.url) == source_id) {
      const std::string url = source.url;
      const auto previous = s_sources;
      if (!aniketos::payload_catalog::remove_source(&s_sources, url))
        return false;
      if (!save_sources()) {
        s_sources = previous;
        return false;
      }
      reload(true);
      aniketos::shellui::settings::refresh_shown();
      return true;
    }
  }
  return false;
}

void clear_cache() {
  for (const char *directory : {kCacheUser, kCacheData}) {
    DIR *dir = opendir(directory);
    if (!dir)
      continue;
    struct dirent *entry = nullptr;
    while ((entry = readdir(dir)) != nullptr) {
      if (std::strncmp(entry->d_name, "catalog-", 8) != 0 &&
          std::strncmp(entry->d_name, "icons-", 6) != 0) {
        continue;
      }
      const std::string path = std::string(directory) + "/" + entry->d_name;
      unlink(path.c_str());
    }
    closedir(dir);
  }
  reload(true);
  aniketos::shellui::settings::refresh_shown();
}

std::string last_refresh_text() {
  long long newest = 0;
  for (const auto &source : s_sources.sources) {
    const std::string path =
        std::string(kCacheData) + "/catalog-" +
        aniketos::payload_catalog::source_hash8(source.url) + ".status.json";
    newest = std::max(newest, mtime_of(path));
  }
  if (newest <= 0)
    return toolbox_i18n::tr("payload_center.never");
  struct tm value {};
  const time_t stamp = static_cast<time_t>(newest);
  localtime_r(&stamp, &value);
  char text[32] = {};
  std::snprintf(text, sizeof(text), "%04d-%02d-%02d", value.tm_year + 1900,
                value.tm_mon + 1, value.tm_mday);
  return text;
}

}
