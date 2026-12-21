/* Copyright (C) 2025 OnionHEN / LightningMods — OnPress payloads / auto-start */
#include "onpress.hpp"
#include "payload_center.hpp"
#include "shellui_payload_state.hpp"
#include "shellui_payloads.hpp"

#include <aniketos/proc_query.h>

#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <fcntl.h>
#include <pthread.h>
#include <string>
#include <string_view>
#include <unistd.h>

void *load_payload_thread(void *args);

namespace {

constexpr const char *kUpdatePrefix = "id_payload_update_";
constexpr const char *kRemovePrefix = "id_payload_remove_";
constexpr const char *kRunPrefix = "id_payload_run_";

PayloadEntry *payload_for_control(const std::string &control_id,
                                  std::string_view prefix) {
  if (!std::string_view(control_id).starts_with(prefix)) {
    return nullptr;
  }
  const std::string_view id = std::string_view(control_id).substr(prefix.size());
  for (auto &entry : g_ui.payloads_list) {
    if (std::string_view(entry.id) == id) {
      return &entry;
    }
  }
  return nullptr;
}

bool control_enabled(const std::string &value) {
  return value == "1" || value == "true";
}

}

void shellui_payload_start(const PayloadEntry &entry) {
  pthread_t thread;
  auto *info = new PayloadEntry(entry);
  if (pthread_create(&thread, nullptr, load_payload_thread, info) == 0) {
    pthread_detach(thread);
    return;
  }
  delete info;
  notify("notify.payload.launch_failed", entry.path.c_str(), entry.tid.c_str());
}

bool shellui_payload_stop(const PayloadEntry &entry) {
  char pid_path[256];
  const int pid = static_cast<int>(shellui_payload_resolve_recorded_pid(
      entry.tid.c_str(), pid_path, sizeof(pid_path)));
  if (pid <= 1) {
    return false;
  }
  IPC_Client::getInstance(false).ForceKillPID(pid);
  for (int attempt = 0; attempt < 20; ++attempt) {
    if (!aniketos_proc_is_alive(static_cast<pid_t>(pid))) {
      unlink(pid_path);
      notify("notify.process.killed", entry.name.c_str());
      return true;
    }
    usleep(50 * 1000);
  }
  return false;
}

static OnPressResult prefix_id_payload_run(OnPressContext &ctx) {
  if (!std::string_view(ctx.id).starts_with(kRunPrefix)) {
    return OnPressResult::NotMine;
  }
  ctx.dirty = false;
  PayloadEntry *entry = payload_for_control(ctx.id, kRunPrefix);
  if (!entry) {
    return OnPressResult::Consumed;
  }

  const bool running = shellui_payload_is_running(entry->tid.c_str());
  const bool enabled = control_enabled(ctx.value);
  if (enabled && !running) {
    shellui_payload_start(*entry);
  } else if (!enabled && running) {
    shellui_payload_stop(*entry);
  }
  return OnPressResult::Consumed;
}

bool shellui_payload_set_autostart(PayloadEntry &entry, bool enabled) {
  const std::string marker = entry.shellui_path + ".auto_start";
  if (!enabled) {
    unlink(marker.c_str());
    return true;
  }

  std::vector<PayloadEntry *> ordered;
  ordered.reserve(g_ui.payloads_list.size() + 1);
  for (auto &other : g_ui.payloads_list) {
    if (other.id == entry.id) {
      continue;
    }
    if (access((other.shellui_path + ".auto_start").c_str(), F_OK) != 0) {
      continue;
    }
    ordered.push_back(&other);
  }
  ordered.push_back(&entry);

  bool saved = true;
  for (std::size_t i = 0; i < ordered.size(); ++i) {
    AniketosPayloadConfig config;
    aniketos_payload_config_load(ordered[i]->shellui_path.c_str(), &config);
    config.priority = std::max(
        0, ANIKETOS_PAYLOAD_PRIORITY_MAX - static_cast<int>(i) * 10);
    if (!aniketos_payload_config_save(ordered[i]->shellui_path.c_str(),
                                      &config)) {
      notify("notify.payload.config_save_failed", ordered[i]->name.c_str());
      saved = false;
    }
    ordered[i]->config = config;
  }

  const int fd = open(marker.c_str(), O_CREAT | O_WRONLY | O_TRUNC, 0666);
  if (fd < 0) {
    notify("notify.payload.autostart_file");
    return false;
  }
  close(fd);
  return saved;
}

static OnPressResult update_payload(OnPressContext &ctx) {
  ctx.dirty = false;
  PayloadEntry *entry = payload_for_control(ctx.id, kUpdatePrefix);
  if (entry && !aniketos::shellui::payload_center::start_update_for_path(
                   entry->shellui_path)) {
    notify("notify.payload_center.not_installable");
  }
  return OnPressResult::Consumed;
}

static OnPressResult remove_payload(OnPressContext &ctx) {
  ctx.dirty = false;
  PayloadEntry *entry = payload_for_control(ctx.id, kRemovePrefix);
  if (entry && !aniketos::shellui::payload_center::remove_installed(
                   entry->id, entry->name)) {
    notify("notify.payload_center.remove_failed");
  }
  return OnPressResult::Consumed;
}

static const OnPressPrefixEntry kPrefix[] = {
    {kUpdatePrefix, update_payload},
    {kRemovePrefix, remove_payload},
    {kRunPrefix, prefix_id_payload_run},
};

const OnPressPrefixEntry *onpress_payloads_prefix(size_t *count) {
  *count = sizeof(kPrefix) / sizeof(kPrefix[0]);
  return kPrefix;
}
