#include "aniketos_shell/toolbox/bt_audio_page.hpp"

#include "bt_audio_status.hpp"
#include "hooked_funcs.hpp"
#include "ipc.hpp"
#include "onpress.hpp"
#include "ps5_settings_ui.hpp"
#include "settings_page_refresh.hpp"
#include "shellui_state.hpp"
#include "toolbox_i18n.hpp"

#include <aniketos/distribution.h>

#include <atomic>
#include <ctime>
#include <mutex>
#include <pthread.h>
#include <string>
#include <string_view>
#include <unistd.h>
#include <utility>

namespace {

using bt_audio_status::Device;
using bt_audio_status::Status;

constexpr const char *kPairPrefix = "id_bt_audio_pair_";
constexpr const char *kUsePrefix = "id_bt_audio_use_";
constexpr const char *kForgetPrefix = "id_bt_audio_forget_";

struct PageState {
  std::mutex mutex;
  Status status;
  std::string shown;
  std::string latest;
};

PageState s_page;
std::atomic<bool> s_poll_alive{false};
std::atomic<time_t> s_last_tick{0};

bool store_status(const std::string &json) {
  Status status;
  if (!bt_audio_status::unpack(json, &status))
    return false;
  std::lock_guard<std::mutex> lock(s_page.mutex);
  s_page.status = std::move(status);
  s_page.latest = json;
  return true;
}

Status current_status() {
  std::lock_guard<std::mutex> lock(s_page.mutex);
  return s_page.status;
}

void *poll_worker(void *) {
  IPC_Client &ipc = IPC_Client::getInstance(true);
  while (std::time(nullptr) - s_last_tick.load(std::memory_order_relaxed) < 3) {
    std::string json;
    if (ipc.BtAudioStatus(json))
      store_status(json);
    usleep(1000 * 1000);
  }
  s_poll_alive.store(false, std::memory_order_release);
  return nullptr;
}

std::string status_text(const Status &status) {
  if (!g_settings.bt_audio_enabled)
    return toolbox_i18n::tr("bt_audio.state.off");
  const size_t space = status.detail.find(' ');
  const std::string detail_tail =
      space == std::string::npos ? std::string() : status.detail.substr(space + 1);
  const std::string name = status.device.empty() ? detail_tail : status.device;
  if (!status.running || status.state == "off" || status.state == "starting" ||
      status.state == "stopped")
    return toolbox_i18n::tr("bt_audio.state.starting");
  if (status.state == "streaming" || status.state == "connected") {
    std::string text =
        toolbox_i18n::format("bt_audio.state.playing_fmt", name.c_str());
    if (status.battery >= 0)
      text += " · " + toolbox_i18n::format("bt_audio.battery_fmt", status.battery);
    return text;
  }
  if (status.state == "scanning")
    return toolbox_i18n::tr("bt_audio.state.scanning");
  if (status.state == "waiting-selection")
    return toolbox_i18n::tr("bt_audio.state.choose");
  if (status.state == "pairing")
    return toolbox_i18n::format("bt_audio.state.pairing_fmt", name.c_str());
  if (status.state == "connecting")
    return toolbox_i18n::format("bt_audio.state.connecting_fmt", name.c_str());
  if (status.state == "reconnecting")
    return toolbox_i18n::tr("bt_audio.state.reconnecting");
  if (status.state == "error")
    return toolbox_i18n::format("bt_audio.state.error_fmt", detail_tail.c_str());
  return toolbox_i18n::tr("bt_audio.state.disconnected");
}

const char *adapter_text() {
  switch (g_settings.bt_audio_adapter) {
  case 1:
    return toolbox_i18n::tr("bt_audio.adapter.console");
  case 2:
    return toolbox_i18n::tr("bt_audio.adapter.usb");
  default:
    return toolbox_i18n::tr("bt_audio.adapter.auto");
  }
}

std::string device_title(const Device &device) {
  return device.name.empty() ? device.address : device.name;
}

bool page_model(ps5ui::Node &model) {
  const Status status = current_status();
  const bool enabled = g_settings.bt_audio_enabled;
  const bool linked = status.state == "streaming" ||
                      status.state == "connected" ||
                      status.state == "connecting" || status.state == "pairing";
  ps5ui::Page page("id_bt_audio_page", toolbox_i18n::tr("bt_audio.title"));
  page.root_restorable(false).root_focus("id_bt_audio_enabled");
  page.label("id_bt_audio_info", toolbox_i18n::tr("bt_audio.info"),
             ps5ui::Style::Center)
      .toggle("id_bt_audio_enabled", toolbox_i18n::tr("bt_audio.enabled"), enabled,
              toolbox_i18n::tr("bt_audio.enabled.sub"))
      .label("id_bt_audio_status",
             std::string(toolbox_i18n::tr("bt_audio.status")) + ": " +
                 status_text(status));
  if (enabled && status.running) {
    page.button("id_bt_audio_scan", toolbox_i18n::tr("bt_audio.scan"),
                toolbox_i18n::tr("bt_audio.scan.sub"));
    for (const Device &device : status.found)
      page.button(kPairPrefix + bt_audio_status::address_key(device.address),
                  device_title(device), toolbox_i18n::tr("bt_audio.pair.sub"));
    for (const Device &device : status.saved)
      page.button(kUsePrefix + bt_audio_status::address_key(device.address),
                  device_title(device),
                  toolbox_i18n::tr(device.current && linked
                                       ? "bt_audio.use.current"
                                       : "bt_audio.use.sub"));
    if (status.volume >= 0) {
      const std::string volume = std::to_string(status.volume) + "%";
      page.button("id_bt_audio_volume_up",
                  toolbox_i18n::tr("bt_audio.volume.up"), volume)
          .button("id_bt_audio_volume_down",
                  toolbox_i18n::tr("bt_audio.volume.down"), volume);
    }
    if (linked)
      page.button("id_bt_audio_disconnect",
                  toolbox_i18n::tr("bt_audio.disconnect"));
    for (const Device &device : status.saved)
      page.button(kForgetPrefix + bt_audio_status::address_key(device.address),
                  toolbox_i18n::format("bt_audio.forget_fmt",
                                       device_title(device).c_str()),
                  std::nullopt, std::nullopt, std::nullopt, ps5ui::Style::None,
                  toolbox_i18n::tr("bt_audio.forget.confirm"),
                  toolbox_i18n::confirm_phrase());
  }
  page.button("id_bt_audio_adapter", toolbox_i18n::tr("bt_audio.adapter"),
              adapter_text())
      .label("id_bt_audio_adapter_info", toolbox_i18n::tr("bt_audio.adapter.info"))
      .label("id_bt_audio_firmware",
             std::string(toolbox_i18n::tr("bt_audio.adapter.firmware")) + ": " +
                 ANIKETOS_DIST_DATA_ROOT "/bt_audio/firmware");
  model = page.root();
  return true;
}

OnPressResult send_command(OnPressContext &ctx, const char *command,
                           const std::string &argument) {
  ctx.dirty = false;
  std::string json;
  const bool done =
      IPC_Client::getInstance(true).BtAudioCommand(command, argument, json);
  if (!done)
    notify("notify.bt_audio.command_failed");
  if (store_status(json))
    aniketos::shellui::settings::refresh(ctx.instance);
  return OnPressResult::Consumed;
}

OnPressResult id_bt_audio_enabled(OnPressContext &ctx) {
  const bool enabled = ctx.value == "1" || ctx.value == "true";
  if (enabled == g_settings.bt_audio_enabled)
    return OnPressResult::EarlyReturn;
  g_settings.bt_audio_enabled = enabled;
  ctx.reload_util = true;
  return OnPressResult::Handled;
}

OnPressResult id_bt_audio_scan(OnPressContext &ctx) {
  return send_command(ctx, "scan", "");
}

OnPressResult id_bt_audio_disconnect(OnPressContext &ctx) {
  return send_command(ctx, "disconnect", "");
}

OnPressResult step_volume(OnPressContext &ctx, bool up) {
  const int volume = current_status().volume;
  if (volume < 0) {
    ctx.dirty = false;
    aniketos::shellui::settings::refresh(ctx.instance);
    return OnPressResult::Consumed;
  }
  return send_command(
      ctx, "volume", std::to_string(bt_audio_status::volume_step(volume, up)));
}

OnPressResult id_bt_audio_volume_up(OnPressContext &ctx) {
  return step_volume(ctx, true);
}

OnPressResult id_bt_audio_volume_down(OnPressContext &ctx) {
  return step_volume(ctx, false);
}

OnPressResult id_bt_audio_adapter(OnPressContext &ctx) {
  g_settings.bt_audio_adapter = (g_settings.bt_audio_adapter + 1) % 3;
  ctx.reload_util = true;
  aniketos::shellui::settings::refresh(ctx.instance);
  return OnPressResult::Consumed;
}

OnPressResult send_with_address(OnPressContext &ctx, const char *prefix,
                                const char *command) {
  const std::string address = bt_audio_status::address_from_key(
      ctx.id.substr(std::string_view(prefix).size()));
  if (address.empty())
    return OnPressResult::NotMine;
  return send_command(ctx, command, address);
}

OnPressResult id_bt_audio_pair(OnPressContext &ctx) {
  return send_with_address(ctx, kPairPrefix, "connect");
}

OnPressResult id_bt_audio_use(OnPressContext &ctx) {
  return send_with_address(ctx, kUsePrefix, "connect");
}

OnPressResult id_bt_audio_forget(OnPressContext &ctx) {
  return send_with_address(ctx, kForgetPrefix, "forget");
}

const OnPressExactEntry kExact[] = {
    {"id_bt_audio_enabled", id_bt_audio_enabled},
    {"id_bt_audio_scan", id_bt_audio_scan},
    {"id_bt_audio_disconnect", id_bt_audio_disconnect},
    {"id_bt_audio_volume_up", id_bt_audio_volume_up},
    {"id_bt_audio_volume_down", id_bt_audio_volume_down},
    {"id_bt_audio_adapter", id_bt_audio_adapter},
};

const OnPressPrefixEntry kPrefix[] = {
    {kPairPrefix, id_bt_audio_pair},
    {kUsePrefix, id_bt_audio_use},
    {kForgetPrefix, id_bt_audio_forget},
};

}

const OnPressExactEntry *onpress_bt_audio_exact(size_t *count) {
  *count = sizeof(kExact) / sizeof(kExact[0]);
  return kExact;
}

const OnPressPrefixEntry *onpress_bt_audio_prefix(size_t *count) {
  *count = sizeof(kPrefix) / sizeof(kPrefix[0]);
  return kPrefix;
}

namespace BtAudioPage {

void GenerateXml(std::string &xml) {
  std::string json;
  const bool fresh =
      IPC_Client::getInstance(true).BtAudioStatus(json) && store_status(json);
  {
    std::lock_guard<std::mutex> lock(s_page.mutex);
    if (!fresh) {
      s_page.status = {};
      s_page.latest.clear();
    }
    s_page.shown = s_page.latest;
  }
  ps5ui::Node model;
  page_model(model);
  xml = aniketos::shellui::settings::publish(model, page_model);
}

void Tick() {
  if (g_ui.active_page != toolbox::Page::BtAudio)
    return;
  s_last_tick.store(std::time(nullptr), std::memory_order_relaxed);
  if (!s_poll_alive.exchange(true, std::memory_order_acq_rel)) {
    pthread_t thread{};
    if (pthread_create(&thread, nullptr, poll_worker, nullptr) == 0)
      pthread_detach(thread);
    else
      s_poll_alive.store(false, std::memory_order_release);
  }
  bool changed = false;
  {
    std::lock_guard<std::mutex> lock(s_page.mutex);
    changed = s_page.latest != s_page.shown;
    s_page.shown = s_page.latest;
  }
  if (changed)
    aniketos::shellui::settings::refresh_shown();
}

}
