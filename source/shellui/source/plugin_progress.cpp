/* Copyright (C) 2025 OnionHEN / LightningMods */

#include "plugin_progress.hpp"

#include "dynamic_ui_runtime.hpp"
#include "hook_lifecycle.hpp"
#include "progress_auto_return.hpp"
#include "progress_ui3.hpp"
#include "ps5_settings_ui.hpp"
#include "shellui_state.hpp"
#include "toolbox_i18n.hpp"
#include "toolbox_navigation.hpp"

#include <aniketos/ipc_client.hpp>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <memory>
#include <mutex>
#include <pthread.h>
#include <string>
#include <unistd.h>

namespace {

using progress_ui3::append_panel;
using progress_ui3::BoundWidget;
using progress_ui3::new_update_progress_panel;
using progress_ui3::pin_widget;
using progress_ui3::read_progress_bar_progress;
using progress_ui3::release_widget;
using progress_ui3::set_label_text;
using progress_ui3::set_progress_bar_progress;
using progress_ui3::set_progress_bar_status;
using progress_ui3::widget_child_at;
using progress_ui3::widget_children_count;

constexpr std::string_view kCustomElementId = "id_plugin_progress_custom";
constexpr int kStartWaitStepMs = 100;
constexpr int kStartWaitMaxSteps = 25;
constexpr int kCleanupWaitMs = 300;

enum class ProgressState { Idle, Running, Ok, Error };

struct PluginProgress {
  std::mutex mu;
  ProgressState state = ProgressState::Idle;
  int progress = 0;
  int displayed_progress = 0;
  std::string plugin_id;
  std::string plugin_name;
  bool is_start = false;
  bool inventory_updated = false;
  std::string phase;
  BoundWidget page;
  BoundWidget host;
  BoundWidget panel;
  BoundWidget title_label;
  BoundWidget phase_label;
  BoundWidget percent_label;
  BoundWidget cancel_label;
  BoundWidget progress_bar;
  std::string applied_title;
  std::string applied_phase;
  std::string applied_percent;
  bool percent_applied = false;
  bool cancel_cleared = false;
  int applied_progress = -1;
  int applied_bar_status = -1;
};

struct WorkerArgs {
  uint64_t generation = 0;
  std::string plugin_id;
  bool is_start = false;
};

struct Presentation {
  std::string title;
  std::string phase;
  std::string percent;
  int bar_progress = 0;
  int bar_status = 0;
};

PluginProgress g_progress;
std::atomic<uint64_t> g_session_generation{0};
toolbox::ProgressAutoReturn g_plugin_auto_return(
    {toolbox::Page::PluginProgress, 800, 2000});

bool session_is_current(uint64_t generation) {
  return g_session_generation.load(std::memory_order_acquire) == generation;
}

void release_bound_widgets_locked() {
  release_widget(g_progress.host);
  release_widget(g_progress.panel);
  release_widget(g_progress.title_label);
  release_widget(g_progress.phase_label);
  release_widget(g_progress.percent_label);
  release_widget(g_progress.cancel_label);
  release_widget(g_progress.progress_bar);
  g_progress.applied_title.clear();
  g_progress.applied_phase.clear();
  g_progress.applied_percent.clear();
  g_progress.percent_applied = false;
  g_progress.cancel_cleared = false;
  g_progress.applied_progress = -1;
  g_progress.applied_bar_status = -1;
}

void reset_progress_locked() {
  release_bound_widgets_locked();
  g_progress.state = ProgressState::Idle;
  g_progress.progress = 0;
  g_progress.displayed_progress = 0;
  g_progress.plugin_id.clear();
  g_progress.plugin_name.clear();
  g_progress.is_start = false;
  g_progress.inventory_updated = false;
  g_progress.phase.clear();
  g_plugin_auto_return.reset();
  release_widget(g_progress.page);
}

void advance_displayed_progress_locked() {
  if (g_progress.state != ProgressState::Running)
    return;
  const int target = std::clamp(g_progress.progress, 0, 100);
  if (g_progress.displayed_progress > target)
    g_progress.displayed_progress = target;
  else if (g_progress.displayed_progress < target)
    ++g_progress.displayed_progress;
}

Presentation presentation_locked() {
  Presentation view;
  view.title = g_progress.plugin_name.empty() ? g_progress.plugin_id
                                              : g_progress.plugin_name;
  switch (g_progress.state) {
  case ProgressState::Running:
    if (g_progress.is_start) {
      view.phase = toolbox_i18n::tr(
          g_progress.phase == "loading_ui"
              ? "plugins.external.progress_starting_sub"
              : "plugins.external.progress_starting");
    } else {
      view.phase = toolbox_i18n::tr(
          g_progress.phase == "cleaning_ui"
              ? "plugins.external.progress_stopping_sub"
              : "plugins.external.progress_stopping");
    }
    view.bar_progress = g_progress.displayed_progress;
    view.percent = std::to_string(view.bar_progress) + '%';
    return view;
  case ProgressState::Ok:
    view.phase = toolbox_i18n::tr("plugins.external.progress_completed");
    view.percent = "100%";
    view.bar_progress = 100;
    return view;
  case ProgressState::Error:
    view.phase = toolbox_i18n::tr("plugins.external.progress_failed");
    view.bar_progress = std::clamp(g_progress.progress, 0, 100);
    view.bar_status = 2;
    return view;
  case ProgressState::Idle:
    view.phase.clear();
    return view;
  }
  return view;
}

void apply_progress_locked() {
  if (!g_progress.progress_bar.object)
    return;

  advance_displayed_progress_locked();
  const Presentation view = presentation_locked();

  if (g_progress.title_label.object &&
      g_progress.applied_title != view.title) {
    if (set_label_text(g_progress.title_label.object, view.title))
      g_progress.applied_title = view.title;
  }
  if (g_progress.phase_label.object &&
      g_progress.applied_phase != view.phase) {
    if (set_label_text(g_progress.phase_label.object, view.phase))
      g_progress.applied_phase = view.phase;
  }
  if (g_progress.percent_label.object &&
      (!g_progress.percent_applied ||
       g_progress.applied_percent != view.percent)) {
    if (set_label_text(g_progress.percent_label.object, view.percent)) {
      g_progress.applied_percent = view.percent;
      g_progress.percent_applied = true;
    }
  }
  if (g_progress.cancel_label.object && !g_progress.cancel_cleared) {
    if (set_label_text(g_progress.cancel_label.object, ""))
      g_progress.cancel_cleared = true;
  }

  const float normalized = static_cast<float>(view.bar_progress) / 100.0f;
  float actual = 0.0f;
  const bool readback =
      read_progress_bar_progress(g_progress.progress_bar.object, actual);
  const bool differs = !readback || !std::isfinite(actual) ||
                       std::abs(actual - normalized) > 0.001f;
  const bool needs_write =
      readback ? differs : g_progress.applied_progress != view.bar_progress;
  if (needs_write && set_progress_bar_progress(g_progress.progress_bar.object,
                                                normalized)) {
    g_progress.applied_progress = view.bar_progress;
  } else if (readback && g_progress.applied_progress != view.bar_progress) {
    g_progress.applied_progress = view.bar_progress;
  }
  if (g_progress.applied_bar_status != view.bar_status) {
    if (set_progress_bar_status(g_progress.progress_bar.object,
                                view.bar_status))
      g_progress.applied_bar_status = view.bar_status;
  }
}

bool build_and_append_panel_locked(MonoObject *widget) {
  if (g_progress.host.object == widget && g_progress.panel.object) {
    apply_progress_locked();
    return true;
  }

  release_bound_widgets_locked();

  MonoObject *panel = new_update_progress_panel();
  if (!panel)
    return false;

  if (!pin_widget(g_progress.host, widget, "host widget") ||
      !pin_widget(g_progress.panel, panel, "panel")) {
    release_bound_widgets_locked();
    return false;
  }

  if (!append_panel(widget, panel)) {
    release_bound_widgets_locked();
    return false;
  }

  if (widget_children_count(panel) < 5) {
    release_bound_widgets_locked();
    return false;
  }

  if (!pin_widget(g_progress.title_label, widget_child_at(panel, 0),
                  "title") ||
      !pin_widget(g_progress.phase_label, widget_child_at(panel, 1),
                  "phase") ||
      !pin_widget(g_progress.progress_bar, widget_child_at(panel, 2),
                  "bar") ||
      !pin_widget(g_progress.percent_label, widget_child_at(panel, 3),
                  "percent") ||
      !pin_widget(g_progress.cancel_label, widget_child_at(panel, 4),
                  "cancel")) {
    release_bound_widgets_locked();
    return false;
  }

  apply_progress_locked();
  return true;
}

void apply_inventory_update_locked() {
  if (g_progress.inventory_updated)
    return;
  auto it = std::ranges::find(g_ui.external_plugins, g_progress.plugin_id,
                              &PluginInventoryItem::plugin_id);
  if (it != g_ui.external_plugins.end())
    it->running = g_progress.is_start;
  g_progress.inventory_updated = true;
}

void *plugin_progress_worker(void *raw) {
  std::unique_ptr<WorkerArgs> args(static_cast<WorkerArgs *>(raw));
  const uint64_t generation = args->generation;
  const std::string &plugin_id = args->plugin_id;
  const bool is_start = args->is_start;

  {
    std::lock_guard<std::mutex> lock(g_progress.mu);
    if (!session_is_current(generation))
      return nullptr;
    g_progress.progress = 20;
  }

  IPC_Client &ipc = IPC_Client::getInstance(false);
  const bool ok =
      is_start ? ipc.StartPlugin(plugin_id) : ipc.StopPlugin(plugin_id);
  if (!session_is_current(generation))
    return nullptr;

  if (!ok) {
    std::lock_guard<std::mutex> lock(g_progress.mu);
    if (!session_is_current(generation))
      return nullptr;
    g_progress.state = ProgressState::Error;
    return nullptr;
  }

  if (is_start) {
    {
      std::lock_guard<std::mutex> lock(g_progress.mu);
      if (!session_is_current(generation))
        return nullptr;
      g_progress.progress = 55;
      g_progress.phase = "loading_ui";
    }

    for (int step = 0; step < kStartWaitMaxSteps; ++step) {
      usleep(kStartWaitStepMs * 1000);
      if (!session_is_current(generation))
        return nullptr;

      const auto links =
          aniketos::shellui::dynamic_ui::plugin_settings_links();
      const bool found = std::ranges::any_of(links, [&](const auto &link) {
        return link.plugin_id == plugin_id;
      });
      if (found)
        break;

      {
        std::lock_guard<std::mutex> lock(g_progress.mu);
        if (!session_is_current(generation))
          return nullptr;
        if (g_progress.progress < 90)
          ++g_progress.progress;
      }
    }
  } else {
    {
      std::lock_guard<std::mutex> lock(g_progress.mu);
      if (!session_is_current(generation))
        return nullptr;
      g_progress.progress = 75;
      g_progress.phase = "cleaning_ui";
    }
    usleep(kCleanupWaitMs * 1000);
  }

  {
    std::lock_guard<std::mutex> lock(g_progress.mu);
    if (!session_is_current(generation))
      return nullptr;
    g_progress.progress = 100;
    g_progress.state = ProgressState::Ok;
  }
  return nullptr;
}

}

bool plugin_progress_open_page(void) {
  return toolbox_push_resource("plugin_progress.xml");
}

void plugin_progress_show(std::string_view plugin_id, bool start) {
  if (!shellui_hooks_are_ready())
    return;

  std::string display_name(plugin_id);
  const auto found = std::ranges::find(g_ui.external_plugins, plugin_id,
                                       &PluginInventoryItem::plugin_id);
  if (found != g_ui.external_plugins.end() && !found->name.empty())
    display_name = found->name;

  const uint64_t generation =
      g_session_generation.fetch_add(1, std::memory_order_acq_rel) + 1;
  {
    std::lock_guard<std::mutex> lock(g_progress.mu);
    reset_progress_locked();
    g_progress.state = ProgressState::Running;
    g_progress.plugin_id = plugin_id;
    g_progress.plugin_name = display_name;
    g_progress.is_start = start;
    g_progress.progress = 10;
    g_progress.displayed_progress = 0;
    g_progress.phase = start ? "starting" : "stopping";
  }

  std::unique_ptr<WorkerArgs> args(
      new WorkerArgs{generation, std::string(plugin_id), start});
  pthread_t thread;
  if (pthread_create(&thread, nullptr, plugin_progress_worker, args.get())) {
    std::lock_guard<std::mutex> lock(g_progress.mu);
    if (session_is_current(generation))
      g_progress.state = ProgressState::Error;
    return;
  }
  args.release();
  pthread_detach(thread);
}

void generate_plugin_progress_xml(std::string &xml_buffer) {
  std::string title;
  {
    std::lock_guard<std::mutex> lock(g_progress.mu);
    title = g_progress.plugin_name.empty()
                ? toolbox_i18n::tr("plugins.external.progress_title")
                : g_progress.plugin_name;
  }
  ps5ui::Page page("id_plugin_progress", title);
  page.root_list_size("1340,740")
      .root_restorable(false)
      .user_custom(std::string(kCustomElementId));
  xml_buffer = page.build();
}

void plugin_progress_attach_panel(std::string_view id, MonoObject *widget) {
  if (id != kCustomElementId || !widget)
    return;
  std::lock_guard<std::mutex> lock(g_progress.mu);
  (void)build_and_append_panel_locked(widget);
}

void plugin_progress_bind_page(MonoObject *page) {
  if (!page)
    return;
  std::lock_guard<std::mutex> lock(g_progress.mu);
  if (g_progress.page.object == page)
    return;
  release_widget(g_progress.page);
  (void)pin_widget(g_progress.page, page, "page");
}

bool plugin_progress_handle_popping(MonoObject *outgoing) {
  std::lock_guard<std::mutex> lock(g_progress.mu);
  if (!outgoing || outgoing != g_progress.page.object)
    return false;

  if (g_progress.state == ProgressState::Ok)
    apply_inventory_update_locked();
  g_session_generation.fetch_add(1, std::memory_order_acq_rel);
  reset_progress_locked();
  return true;
}

void shellui_poll_plugin_progress(void) {
  toolbox::ProgressOutcome outcome = toolbox::ProgressOutcome::Ongoing;
  {
    std::lock_guard<std::mutex> lock(g_progress.mu);
    apply_progress_locked();
    if (g_progress.state == ProgressState::Ok) {
      apply_inventory_update_locked();
      outcome = toolbox::ProgressOutcome::Success;
    } else if (g_progress.state == ProgressState::Error) {
      outcome = toolbox::ProgressOutcome::Failed;
    }
  }
  g_plugin_auto_return.poll(outcome);
}
