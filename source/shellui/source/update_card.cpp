#include "update_card.hpp"

#include "external_symbols.hpp"
#include "hooked_funcs.hpp"
#include "ipc.hpp"
#include "onion_cjson.hpp"
#include "settings_page_refresh.hpp"
#include "shellui_state.hpp"
#include "toolbox_i18n.hpp"
#include "aniketos_shell/core/embedded_assets.hpp"
#include "aniketos_ui/home_scene.hpp"
#include "aniketos_ui/mono_property_cache.hpp"
#include "aniketos_ui/mono_reflect.hpp"
#include "aniketos_ui/pui_primitives.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <mutex>
#include <pthread.h>
#include <string>
#include <unistd.h>
#include <vector>

namespace {

namespace Pui = AniketosUI::Pui;
using AniketosUI::Color;
using AniketosUI::MonoPropertyCache::Get;
using AniketosUI::MonoPropertyCache::Set;
using AniketosUI::MonoPropertyCache::SetInvoke;

constexpr float kUpdateHeight = 440.0f;
constexpr float kFallbackWidth = 1312.0f;
constexpr int kUnreachableAfter = 3;
constexpr std::uint64_t kIdleStopMs = 5000;
constexpr std::uint64_t kRefreshIntervalMs = 250;

struct Status {
  bool known = false;
  bool unreachable = false;
  std::string state;
  std::string phase;
  std::string error;
  std::string version;
  std::string installed;
  std::string summary;
  int progress = -1;
  long long checked_at = 0;
  std::uint64_t size = 0;
  bool newer = false;
  bool downloaded = false;

};

std::mutex s_status_mu;
Status s_status;
std::atomic<std::uint64_t> s_generation{0};
std::atomic<std::uint64_t> s_alive_generation{0};
std::atomic<std::uint64_t> s_last_tick_ms{0};
std::atomic<std::uint64_t> s_last_refresh_ms{0};

std::uint64_t now_ms() {
  timespec ts{};
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return static_cast<std::uint64_t>(ts.tv_sec) * 1000u +
         static_cast<std::uint64_t>(ts.tv_nsec / 1000000);
}

bool generation_current(std::uint64_t generation) {
  return s_generation.load(std::memory_order_acquire) == generation &&
         now_ms() - s_last_tick_ms.load(std::memory_order_relaxed) <
             kIdleStopMs;
}

std::string format_time(long long stamp) {
  if (stamp <= 0)
    return {};
  struct tm value {};
  const time_t raw = static_cast<time_t>(stamp);
  if (!localtime_r(&raw, &value))
    return {};
  char text[32] = {};
  std::snprintf(text, sizeof(text), "%04d-%02d-%02d %02d:%02d",
                value.tm_year + 1900, value.tm_mon + 1, value.tm_mday,
                value.tm_hour, value.tm_min);
  return text;
}

std::string update_error_text(const std::string &error) {
  static constexpr const char *const kKnown[] = {
      "network",   "protocol", "tls",      "clock",    "hash",
      "signature", "unsigned", "elf",      "io",       "space",
      "busy",      "rejected", "cancelled", "not_found"};
  for (const char *key : kKnown) {
    if (error == key)
      return toolbox_i18n::tr((std::string("hen_update.error.") + key).c_str());
  }
  return toolbox_i18n::tr("hen_update.error.unknown");
}

std::string last_check_text(const Status &s) {
  return s.checked_at
             ? toolbox_i18n::format("hen_update.card.last_check_fmt",
                                    format_time(s.checked_at).c_str())
             : toolbox_i18n::tr("hen_update.card.never");
}

std::string shortened(const std::string &text, std::size_t maximum) {
  if (text.size() <= maximum)
    return text;
  std::size_t at = text.rfind(' ', maximum);
  if (at == std::string::npos) {
    at = maximum;
    while (at > 0 &&
           (static_cast<unsigned char>(text[at]) & 0xc0u) == 0x80u)
      --at;
  }
  return text.substr(0, at) + "…";
}

long long integer_item(const cJSON *object, const char *key,
                       long long fallback) {
  const cJSON *value = onion_cjson::item(object, key);
  return cJSON_IsNumber(value) ? static_cast<long long>(value->valuedouble)
                               : fallback;
}

bool parse_update(const std::string &json, Status *next) {
  onion_cjson::Root root(json);
  if (!root || !cJSON_IsObject(root.get()))
    return false;
  next->known = true;
  next->state = onion_cjson::string_item(root.get(), "state", "idle");
  next->phase = onion_cjson::string_item(root.get(), "phase", "");
  next->error = onion_cjson::string_item(root.get(), "error", "");
  next->version = onion_cjson::string_item(root.get(), "version", "");
  next->installed = onion_cjson::string_item(root.get(), "installed", "");
  next->summary = onion_cjson::string_item(root.get(), "summary", "");
  next->progress = onion_cjson::int_item(root.get(), "progress", -1);
  next->checked_at = integer_item(root.get(), "checked_at", 0);
  const long long size = integer_item(root.get(), "size", 0);
  next->size = size > 0 ? static_cast<std::uint64_t>(size) : 0;
  next->newer = onion_cjson::bool_item(root.get(), "newer");
  next->downloaded = onion_cjson::bool_item(root.get(), "downloaded");
  return true;
}

void *poll_worker(void *raw) {
  const std::uint64_t generation = static_cast<std::uint64_t>(
      reinterpret_cast<std::uintptr_t>(raw));
  IPC_Client &ipc = IPC_Client::getInstance(true);
  int failures = 0;
  while (generation_current(generation)) {
    Status next;
    {
      std::lock_guard<std::mutex> lock(s_status_mu);
      next = s_status;
    }
    next.unreachable = false;
    std::string json;
    if (ipc.UpdateStatus(json) && parse_update(json, &next)) {
      failures = 0;
    } else {
      ++failures;
      next.unreachable = failures >= kUnreachableAfter;
    }
    {
      std::lock_guard<std::mutex> lock(s_status_mu);
      if (generation_current(generation))
        s_status = next;
    }
    for (int i = 0; i < 10 && generation_current(generation); ++i)
      usleep(100 * 1000);
  }
  std::uint64_t mine = generation;
  s_alive_generation.compare_exchange_strong(mine, 0);
  return nullptr;
}

void start_poll() {
  const std::uint64_t generation =
      s_generation.fetch_add(1, std::memory_order_acq_rel) + 1;
  {
    std::lock_guard<std::mutex> lock(s_status_mu);
    s_status = {};
  }
  s_last_tick_ms.store(now_ms(), std::memory_order_relaxed);
  s_alive_generation.store(generation);
  pthread_t thread;
  if (pthread_create(&thread, nullptr, poll_worker,
                     reinterpret_cast<void *>(
                         static_cast<std::uintptr_t>(generation))) == 0) {
    pthread_detach(thread);
  } else {
    s_alive_generation.store(0);
  }
}

void stop_poll() {
  s_generation.fetch_add(1, std::memory_order_acq_rel);
  s_alive_generation.store(0);
}

constexpr Color rgb(std::uint32_t hex, float alpha = 1.0f) {
  return {((hex >> 16) & 0xff) / 255.0f, ((hex >> 8) & 0xff) / 255.0f,
          (hex & 0xff) / 255.0f, alpha};
}

constexpr Color kWhite = rgb(0xFFFFFF);
constexpr Color kGreen = rgb(0x2ECC71);
constexpr Color kAmber = rgb(0xF5B841);
constexpr Color kRed = rgb(0xE5484D);
constexpr Color kGrey = rgb(0x8A8F98);

struct Card {
  std::uint32_t item_handle = 0;
  MonoObject *item = nullptr;
  std::vector<std::uint32_t> handles;
  Pui::Runtime rt;
  MonoObject *root = nullptr;
  MonoObject *tile = nullptr;
  MonoObject *tile_image = nullptr;
  MonoObject *tile_dot = nullptr;
  MonoObject *heading = nullptr;
  MonoObject *status = nullptr;
  MonoObject *dot = nullptr;
  MonoObject *last = nullptr;
  MonoObject *track = nullptr;
  MonoObject *fill = nullptr;
  MonoObject *percent = nullptr;
  MonoObject *phase = nullptr;
  MonoObject *version = nullptr;
  MonoObject *latest = nullptr;
  MonoObject *note = nullptr;
  float width = 0.0f;
  bool pulse = false;
};

Card s_update;
std::uint32_t s_page_handle = 0;
MonoObject *s_page = nullptr;
std::string s_rows_signature;

bool retain_widget(MonoObject *object, void *context) {
  if (!object || !mono_gchandle_new)
    return false;
  const std::uint32_t handle = mono_gchandle_new(object, 1);
  if (!handle)
    return false;
  static_cast<std::vector<std::uint32_t> *>(context)->push_back(handle);
  return true;
}

bool ui3_runtime(Card &card) {
  if (!Pui::Resolve(card.rt, pui_img, retain_widget, &card.handles))
    return false;
  constexpr const char *kUI3 = "Sce.PlayStation.PUI.UI3";
  card.rt.widget = mono_class_from_name(pui_img, kUI3, "Widget");
  card.rt.panel = mono_class_from_name(pui_img, kUI3, "Panel");
  card.rt.label = mono_class_from_name(pui_img, kUI3, "Label");
  card.rt.image_box = mono_class_from_name(pui_img, kUI3, "ImageBox");
  return card.rt.widget && card.rt.panel && card.rt.label &&
         card.rt.image_box;
}

MonoObject *font(int size, int weight) {
  struct Entry {
    int size;
    int weight;
    std::uint32_t handle;
  };
  static Entry fonts[16];
  static int count = 0;
  for (int i = 0; i < count; ++i) {
    if (fonts[i].size == size && fonts[i].weight == weight)
      return AniketosUI::Reflect::Target(fonts[i].handle);
  }
  MonoObject *made = CreateUIFont(size, 0, weight);
  if (!made || !mono_gchandle_new || count == 16)
    return made;
  const std::uint32_t handle = mono_gchandle_new(made, 1);
  if (!handle)
    return made;
  fonts[count++] = {size, weight, handle};
  return AniketosUI::Reflect::Target(handle);
}

MonoObject *panel(Card &card, const char *name, Color fill, float radius) {
  MonoObject *p = Pui::CreatePanel(card.rt, card.root, name);
  if (!p)
    return nullptr;
  Pui::PanelColor(card.rt, p, fill);
  if (radius > 0.0f)
    Set(card.rt.panel, p, "BorderRadius", radius);
  return p;
}

MonoObject *image(Card &card, const char *name, const char *path) {
  MonoObject *img = Pui::CreateSystemImage(card.rt, card.root, name, "");
  if (!img)
    return nullptr;
  Pui::Adopt(img);
  if (path && path[0])
    Pui::LoadSystemImage(card.rt, img, path);
  return img;
}

MonoObject *label(Card &card, const char *name, int size, int weight,
                  Color color, int horizontal = 0, int lines = 1) {
  MonoObject *l =
      Pui::CreateLabel(card.rt, card.root, name, horizontal, lines);
  if (!l)
    return nullptr;
  if (MonoObject *f = font(size, weight))
    SetInvoke(card.rt.label, l, "Font", f);
  Set(card.rt.label, l, "RenderSync", true);
  Pui::SetColor(card.rt.label, l, "TextColor", color);
  return l;
}

void set_opacity(Card &card, MonoObject *object, float opacity) {
  if (object)
    Set(card.rt.widget, object, "Opacity", opacity);
}

void release_card(Card &card) {
  for (std::uint32_t &handle : card.handles) {
    if (MonoObject *object = AniketosUI::Reflect::Target(handle)) {
      Pui::Forget(object);
      Pui::Disown(object);
    }
    AniketosUI::Reflect::Release(handle);
  }
  AniketosUI::Reflect::Release(card.item_handle);
  card = {};
}

constexpr float kUTileX = 40.0f;
constexpr float kUTileY = 40.0f;
constexpr float kUTile = 240.0f;
constexpr float kUColX = 320.0f;

void layout_update(Card &c, float w) {
  const Pui::Runtime &rt = c.rt;
  c.width = w;
  const float col = w - kUColX - 40.0f;
  Pui::PanelGeometry(rt, c.root, 0, 0, w, kUpdateHeight);
  Pui::PanelGeometry(rt, c.tile, kUTileX, kUTileY, kUTile, kUTile);
  Pui::ImageGeometry(rt, c.tile_image, kUTileX + 20, kUTileY + 20, 200, 200);
  Pui::PanelGeometry(rt, c.tile_dot, kUTileX + kUTile - 26, kUTileY + 14, 14,
                     14);
  Pui::LabelGeometry(rt, c.heading, kUColX, 38, col, 36);
  Pui::LabelGeometry(rt, c.version, kUColX, 72, col, 60);
  Pui::LabelGeometry(rt, c.latest, kUColX, 132, col, 34);
  Pui::PanelGeometry(rt, c.dot, kUColX + 2, 184, 12, 12);
  Pui::LabelGeometry(rt, c.status, kUColX + 26, 172, col - 26, 36);
  Pui::PanelGeometry(rt, c.track, kUColX, 220, col, 10);
  Pui::LabelGeometry(rt, c.percent, kUColX, 240, col, 28);
  Pui::LabelGeometry(rt, c.phase, kUColX, 270, col, 28);
  Pui::LabelGeometry(rt, c.last, kUColX, 298, col, 26);
  Pui::LabelGeometry(rt, c.note, kUColX, 326, col, 96);
}

float item_width(Card &c, MonoObject *item) {
  const float w = Get<float>(c.rt.widget, item, "Width");
  return w >= 900.0f && w <= 4000.0f ? w : kFallbackWidth;
}

bool build_update_card(Card &c, MonoObject *item) {
  if (!ui3_runtime(c))
    return false;
  const Pui::Runtime &rt = c.rt;
  c.root = Pui::CreatePanel(rt, item, "id_update_card_root");
  if (!c.root)
    return false;
  c.tile = panel(c, "id_update_tile", kWhite, 12.0f);
  c.tile_image = image(c, "id_update_tile_image", UpdateManagerIconPath());
  c.tile_dot = panel(c, "id_update_tile_dot", kGrey, 7.0f);
  c.heading = label(c, "id_update_heading", 26, 400, rgb(0xFFFFFF, 0.6f));
  c.version = label(c, "id_update_version", 48, 400, kWhite);
  c.latest = label(c, "id_update_latest", 24, 400, rgb(0xFFFFFF, 0.55f));
  c.dot = panel(c, "id_update_dot", kGrey, 6.0f);
  c.status = label(c, "id_update_status", 26, 400, rgb(0xFFFFFF, 0.85f));
  c.track = panel(c, "id_update_track", rgb(0xFFFFFF, 0.14f), 5.0f);
  c.fill = panel(c, "id_update_fill", kWhite, 5.0f);
  c.percent = label(c, "id_update_percent", 22, 400, rgb(0xFFFFFF, 0.85f));
  c.phase = label(c, "id_update_phase", 20, 400, rgb(0xFFFFFF, 0.5f));
  c.last = label(c, "id_update_last", 20, 400, rgb(0xFFFFFF, 0.45f));
  c.note = label(c, "id_update_note", 20, 400, rgb(0xFFFFFF, 0.55f), 0, 4);
  if (!c.tile || !c.tile_image || !c.tile_dot || !c.heading || !c.version ||
      !c.latest || !c.dot || !c.status || !c.track || !c.fill || !c.percent ||
      !c.phase || !c.last || !c.note)
    return false;
  Pui::LabelText(rt, c.heading, toolbox_i18n::tr("hen_update.title"));
  layout_update(c, item_width(c, item));
  set_opacity(c, c.track, 0.0f);
  set_opacity(c, c.fill, 0.0f);
  set_opacity(c, c.percent, 0.0f);
  set_opacity(c, c.phase, 0.0f);
  set_opacity(c, c.note, 0.0f);
  return true;
}

struct UpdateView {
  Color dot = kGrey;
  bool pulse = false;
  std::string status;
  std::string version;
  std::string latest;
  std::string phase;
  std::string note;
  std::string last;
  float progress = -1.0f;
  bool show_progress = false;
};

UpdateView update_view(const Status &s) {
  UpdateView v;
  v.version = s.installed;
  v.last = last_check_text(s);
  v.latest = s.version.empty()
                 ? toolbox_i18n::tr("hen_update.card.latest_none")
                 : toolbox_i18n::format("hen_update.card.latest_fmt",
                                        s.version.c_str());
  if (s.unreachable) {
    v.dot = kRed;
    v.status = toolbox_i18n::tr("hen_update.card.unreachable");
    v.latest = toolbox_i18n::tr("hen_update.card.latest_none");
    return v;
  }
  if (!s.known) {
    v.dot = kAmber;
    v.pulse = true;
    v.status = toolbox_i18n::tr("hen_update.card.loading");
    v.latest = toolbox_i18n::tr("hen_update.card.latest_none");
    return v;
  }
  if (s.state == "running") {
    v.dot = kAmber;
    v.pulse = true;
    if (s.phase == "download") {
      v.status = toolbox_i18n::tr("hen_update.card.downloading");
      v.phase = toolbox_i18n::tr("hen_update.phase.download");
      v.progress = s.progress >= 0
                       ? static_cast<float>(std::clamp(s.progress, 0, 100)) /
                             100.0f
                       : -1.0f;
      v.show_progress = true;
    } else if (s.phase == "verify") {
      v.status = toolbox_i18n::tr("hen_update.card.verifying");
      v.phase = toolbox_i18n::tr("hen_update.phase.verify");
      v.progress = 1.0f;
      v.show_progress = true;
    } else if (s.phase == "save") {
      v.status = toolbox_i18n::tr("hen_update.card.saving");
      v.phase = toolbox_i18n::tr("hen_update.phase.save");
      v.progress = 1.0f;
      v.show_progress = true;
    } else {
      v.status = toolbox_i18n::tr("hen_update.card.checking");
      v.phase = toolbox_i18n::tr("hen_update.phase.check");
    }
    return v;
  }
  if (s.state == "error") {
    v.dot = s.error == "cancelled" ? kGrey : kRed;
    v.status = s.error == "cancelled"
                   ? toolbox_i18n::tr("hen_update.card.cancelled")
                   : toolbox_i18n::tr("hen_update.card.failed");
    if (s.error != "cancelled")
      v.note = update_error_text(s.error);
    return v;
  }
  if (s.downloaded) {
    v.dot = kGreen;
    v.status = toolbox_i18n::tr("hen_update.card.restart");
    v.note = s.summary;
    return v;
  }
  if (s.newer) {
    v.dot = kAmber;
    v.status = toolbox_i18n::tr("hen_update.card.available");
    v.note = s.summary;
    return v;
  }
  if (s.version.empty()) {
    v.dot = kGrey;
    v.status = toolbox_i18n::tr("hen_update.card.never");
    return v;
  }
  v.dot = kGreen;
  v.status = toolbox_i18n::tr("hen_update.card.up_to_date");
  return v;
}

void maybe_refresh_rows(const Status &s) {
  const std::string signature =
      s.state + "|" + s.phase + "|" + s.version + "|" +
      std::to_string(s.newer) + "|" + std::to_string(s.downloaded);
  if (s_rows_signature.empty()) {
    s_rows_signature = signature;
    return;
  }
  if (signature == s_rows_signature)
    return;
  s_rows_signature = signature;
  if (s_page && s.state != "running")
    aniketos::shellui::settings::refresh(s_page);
}

void refresh_update(const Status &s, const UpdateView &v) {
  Card &c = s_update;
  if (!c.root)
    return;
  const Pui::Runtime &rt = c.rt;
  const float w = item_width(c, c.item);
  if (std::fabs(w - c.width) > 0.5f)
    layout_update(c, w);
  Pui::LabelText(rt, c.version, v.version);
  Pui::LabelText(rt, c.latest, v.latest);
  Pui::LabelText(rt, c.status, v.status);
  Pui::LabelText(rt, c.last, v.last);
  Pui::PanelColor(rt, c.dot, v.dot);
  Pui::PanelColor(rt, c.tile_dot, v.dot);

  const float col = c.width - kUColX - 40.0f;
  if (v.show_progress) {
    set_opacity(c, c.track, 1.0f);
    set_opacity(c, c.fill, 1.0f);
    set_opacity(c, c.percent, 1.0f);
    set_opacity(c, c.phase, v.phase.empty() ? 0.0f : 1.0f);
    const float visible = std::clamp(v.progress, 0.0f, 1.0f);
    Pui::PanelGeometry(rt, c.fill, kUColX, 220,
                       std::max(0.0f, col * visible), 10);
    const int percent =
        v.progress >= 0.0f
            ? static_cast<int>(std::lround(v.progress * 100.0f))
            : -1;
    std::string text;
    if (percent >= 0) {
      const double done =
          static_cast<double>(s.size) * visible / (1024.0 * 1024.0);
      const double total = static_cast<double>(s.size) / (1024.0 * 1024.0);
      text =
          toolbox_i18n::format("hen_update.card.progress_fmt", percent, done,
                               total);
    } else {
      text = toolbox_i18n::tr("hen_update.progress.waiting");
    }
    Pui::LabelText(rt, c.percent, text);
    Pui::LabelText(rt, c.phase, v.phase);
  } else {
    set_opacity(c, c.track, 0.0f);
    set_opacity(c, c.fill, 0.0f);
    set_opacity(c, c.percent, 0.0f);
    set_opacity(c, c.phase, 0.0f);
    Pui::LabelText(rt, c.percent, "");
    Pui::LabelText(rt, c.phase, "");
  }
  Pui::LabelText(rt, c.note, shortened(v.note, 260));
  set_opacity(c, c.note, v.note.empty() ? 0.0f : 1.0f);
  c.pulse = v.pulse;
}

void refresh_cards() {
  Status snapshot;
  {
    std::unique_lock<std::mutex> lock(s_status_mu, std::try_to_lock);
    if (!lock.owns_lock())
      return;
    snapshot = s_status;
  }
  const UpdateView uv = update_view(snapshot);
  refresh_update(snapshot, uv);
  maybe_refresh_rows(snapshot);
  if (!uv.pulse) {
    if (s_update.dot)
      set_opacity(s_update, s_update.dot, 1.0f);
    if (s_update.tile_dot)
      set_opacity(s_update, s_update.tile_dot, 1.0f);
  }
}

void animate(std::uint64_t now) {
  if (!s_update.pulse)
    return;
  const float value =
      0.55f + 0.45f * std::sin(static_cast<float>(now % 1200) / 1200.0f *
                               6.2831853f);
  if (s_update.pulse) {
    set_opacity(s_update, s_update.dot, value);
    set_opacity(s_update, s_update.tile_dot, value);
  }
}

void attach_card(Card &card, MonoObject *item) {
  if (item == card.item && card.root &&
      !AniketosUI::HomeScene::IsDisposed(card.root))
    return;
  if (card.root && !AniketosUI::HomeScene::IsDisposed(card.root))
    Pui::Remove(card.rt, card.root);
  release_card(card);

  card.item_handle = mono_gchandle_new ? mono_gchandle_new(item, 1) : 0;
  if (!card.item_handle)
    return;
  card.item = item;
  if (!build_update_card(card, item)) {
    if (card.root)
      Pui::Remove(card.rt, card.root);
    release_card(card);
    return;
  }
  refresh_cards();
}

}

void update_bind_page(MonoObject *page) {
  if (!page || page == s_page || !mono_gchandle_new)
    return;
  const std::uint32_t handle = mono_gchandle_new(page, 1);
  if (!handle)
    return;
  s_rows_signature.clear();
  AniketosUI::Reflect::Release(s_page_handle);
  s_page_handle = handle;
  s_page = page;
}

bool update_handle_popping(MonoObject *outgoing) {
  if (!outgoing || outgoing != s_page)
    return false;
  stop_poll();
  release_card(s_update);
  s_rows_signature.clear();
  AniketosUI::Reflect::Release(s_page_handle);
  s_page = nullptr;
  return true;
}

void update_attach_card(const std::string &id, MonoObject *item) {
  if (!item)
    return;
  if (id == kUpdateCardId)
    attach_card(s_update, item);
}

namespace UpdateCard {

void Tick() {
  if (g_ui.active_page != toolbox::Page::HenUpdate)
    return;
  if (s_update.root && AniketosUI::HomeScene::IsDisposed(s_update.root))
    release_card(s_update);
  if (!s_update.root)
    return;
  const std::uint64_t now = now_ms();
  s_last_tick_ms.store(now, std::memory_order_relaxed);
  if (s_alive_generation.load() == 0)
    start_poll();
  if (now - s_last_refresh_ms.load(std::memory_order_relaxed) >=
      kRefreshIntervalMs) {
    s_last_refresh_ms.store(now, std::memory_order_relaxed);
    refresh_cards();
  }
  animate(now);
}

}
