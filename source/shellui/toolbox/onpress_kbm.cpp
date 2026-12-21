/* Copyright (C) 2026 AniketosHEN */
#include "onpress.hpp"

#include "aniketos_shell/input/kbm_capture.hpp"
#include "aniketos_ui/monotonic_clock.hpp"
#include "kbm_toolbox_internal.hpp"
#include "remote/toolbox_remote.hpp"
#include "settings_page_refresh.hpp"
#include "toolbox_navigation.hpp"

namespace kbm_toolbox {
namespace {

constexpr uint32_t kCaptureTimeoutMs = 8000;
constexpr uint64_t kPopGiveUpMs = 3000;

struct CaptureState {
  bool active = false;
  Path target;
  MonoObject *page = nullptr;
};
CaptureState s_capture;
MonoObject *s_refresh_page = nullptr;
int s_pending_pops = 0;
uint64_t s_pop_deadline_ms = 0;
MonoObject *s_deleted_page = nullptr;

void begin_capture(const Path &target, MonoObject *page) {
  if (s_capture.active)
    KbmCapture::EndCapture();
  const bool keyboard = KbmCapture::BeginCapture(kCaptureTimeoutMs);
  s_capture = {true, target, page};
  notify(keyboard ? "notify.kbm.capture" : "notify.kbm.capture_mouse_only");
}

void poll_capture() {
  if (!s_capture.active)
    return;
  const KbmCapture::Result result = KbmCapture::PollCapture();
  if (result.state == KbmCapture::State::None)
    return;
  s_capture.active = false;
  KbmCapture::EndCapture();
  if (result.state == KbmCapture::State::TimedOut) {
    notify("notify.kbm.capture_timeout");
    return;
  }
  if (result.state != KbmCapture::State::Captured)
    return;
  const std::string input = input_name(result.input);
  switch (set_input(s_capture.target, result.input, result.modifiers)) {
  case SetInput::Ok:
    notify("notify.kbm.captured", input.c_str());
    s_refresh_page = s_capture.page;
    break;
  case SetInput::Reserved:
    notify("notify.kbm.reserved", input.c_str());
    break;
  case SetInput::Gone:
    notify("notify.kbm.gone");
    break;
  case SetInput::Failed:
    break;
  }
}

bool is_list_field(const std::string &name) {
  static const char *const kNotLists[] = {"on",     "merge", "inherit",
                                          "ix",     "iy",    "repeat",
                                          "name"};
  if (name.starts_with("pb"))
    return false;
  for (const char *not_list : kNotLists)
    if (name == not_list)
      return false;
  return true;
}

void restore_saved_text(OnPressContext &ctx, const Path &path) {
  std::string saved;
  MonoDomain *domain = mono_domain_get ? mono_domain_get() : nullptr;
  if (!domain)
    domain = Root_Domain;
  if (!get_value(path, saved) || !ctx.element || !domain || !set_value_method ||
      !mono_string_new || !mono_runtime_invoke)
    return;
  MonoString *text = mono_string_new(domain, saved.c_str());
  if (!text)
    return;
  void *args[] = {text};
  MonoObject *exception = nullptr;
  mono_runtime_invoke(set_value_method, ctx.element, args, &exception);
}

bool set_value_failure_notified(const Path &path, const std::string &field) {
  return field == "name" || (path.title == "all" && field == "on");
}

OnPressResult on_press(OnPressContext &ctx) {
  Path path;
  if (!parse_id(ctx.id, &path))
    return OnPressResult::NotMine;
  ctx.dirty = false;
  const std::string &field = path.word;

  if (field == "input" || field == "suspend") {
    begin_capture(path, ctx.instance);
    return OnPressResult::Consumed;
  }
  if (field == "nomods") {
    if (clear_modifiers(path))
      s_refresh_page = ctx.instance;
    else
      notify("notify.kbm.gone");
    return OnPressResult::Consumed;
  }
  if (field == "newtpl" || field == "newempty" || field == "reset" ||
      field == "clear") {
    const bool from_template = field == "newtpl" || field == "reset";
    if (create_profile(path, from_template))
      notify(from_template ? "notify.kbm.from_template" : "notify.kbm.emptied");
    s_refresh_page = ctx.instance;
    return OnPressResult::Consumed;
  }
  if (field == "delete") {
    notify(delete_profile(path) ? "notify.kbm.profile_deleted"
                                : "notify.kbm.save_failed");
    s_refresh_page = ctx.instance;
    return OnPressResult::Consumed;
  }
  if (field.starts_with("add")) {
    Path created;
    if (!add_item(path, field.substr(3), &created))
      notify("notify.kbm.limit");
    else if (toolbox_remote_pressing())
      toolbox_remote_open(resource(created));
    else
      toolbox_push_resource(resource(created).c_str());
    return OnPressResult::Consumed;
  }
  if (field.starts_with("del")) {
    const int pages = delete_item(path);
    if (pages == 0) {
      notify("notify.kbm.gone");
    } else if (toolbox_remote_pressing()) {
      toolbox_remote_back(pages);
    } else {
      s_pending_pops = pages;
      s_pop_deadline_ms = AniketosUI::MonotonicMs() + kPopGiveUpMs;
      s_deleted_page = ctx.instance;
    }
    return OnPressResult::Consumed;
  }

  if (set_value(path, ctx.value))
    save(path);
  else if (!set_value_failure_notified(path, field))
    notify("notify.kbm.gone");
  if (field == "name") {
    restore_saved_text(ctx, path);
    return OnPressResult::Consumed;
  }
  return is_list_field(field) ? OnPressResult::Handled
                              : OnPressResult::Consumed;
}

const OnPressPrefixEntry kPrefix[] = {{"id_kbm-", on_press}};

}

void Tick() {
  poll_capture();
  if (s_refresh_page) {
    MonoObject *page = s_refresh_page;
    s_refresh_page = nullptr;
    aniketos::shellui::settings::refresh(page);
  }
  if (s_pending_pops > 0) {
    if (AniketosUI::MonotonicMs() > s_pop_deadline_ms) {
      s_pending_pops = 0;
      aniketos::shellui::settings::refresh(s_deleted_page);
    } else if (!toolbox_is_stack_under_transition() && toolbox_pop_page()) {
      --s_pending_pops;
    }
  }
}

}

const OnPressPrefixEntry *onpress_kbm_prefix(size_t *count) {
  *count = sizeof(kbm_toolbox::kPrefix) / sizeof(kbm_toolbox::kPrefix[0]);
  return kbm_toolbox::kPrefix;
}
