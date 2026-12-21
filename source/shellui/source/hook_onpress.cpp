/* Copyright (C) 2025 OnionHEN / LightningMods */
#include "onpress.hpp"
#include "onpress_policy.hpp"
#include "toolbox_dispatch.hpp"
#include "hooked_funcs.hpp"
#include "shellui_state.hpp"
#include "dynamic_ui_runtime.hpp"
#include "aniketos_shell/system_ui/pin_lock.hpp"

namespace {

using ExactProvider = const OnPressExactEntry *(*)(size_t *);
using PrefixProvider = const OnPressPrefixEntry *(*)(size_t *);

int call_original(MonoObject *instance, MonoObject *element, MonoObject *event) {
  return oOnPress(instance, element, event);
}

OnPressResult try_exact(ExactProvider provider, OnPressContext &ctx) {
  size_t count = 0;
  const OnPressExactEntry *table = provider(&count);
  for (size_t i = 0; i < count; ++i) {
    if (ctx.id == table[i].id)
      return table[i].handler(ctx);
  }
  return OnPressResult::NotMine;
}

OnPressResult try_prefix(PrefixProvider provider, OnPressContext &ctx) {
  size_t count = 0;
  const OnPressPrefixEntry *table = provider(&count);
  for (size_t i = 0; i < count; ++i) {
    if (ctx.id.rfind(table[i].prefix, 0) != 0)
      continue;
    const OnPressResult result = table[i].handler(ctx);
    if (result != OnPressResult::NotMine)
      return result;
  }
  return OnPressResult::NotMine;
}

}

OnPressResult dispatch_toolbox_press(toolbox::OnPressDomain domain,
                                     OnPressContext &ctx) {
  OnPressResult result = OnPressResult::NotMine;

  auto run_prefix = [&](PrefixProvider provider) {
    if (result == OnPressResult::NotMine)
      result = try_prefix(provider, ctx);
  };
  auto run_exact = [&](ExactProvider provider) {
    if (result == OnPressResult::NotMine)
      result = try_exact(provider, ctx);
  };

  switch (domain) {
  case toolbox::OnPressDomain::Root:
    run_exact(onpress_overlay_exact);
    run_exact(onpress_network_exact);
    run_exact(onpress_system_exact);
    run_exact(onpress_misc_root_exact);
    run_exact(onpress_aniketos_exact);
    run_exact(onpress_folders_exact);
    run_prefix(onpress_kbm_prefix);
    run_prefix(onpress_folders_prefix);
    run_exact(onpress_bt_audio_exact);
    run_prefix(onpress_bt_audio_prefix);
    break;
  case toolbox::OnPressDomain::Payloads:
  case toolbox::OnPressDomain::PayloadConfig:
  case toolbox::OnPressDomain::AutoPayloads:
    run_prefix(onpress_payloads_prefix);
    break;
  case toolbox::OnPressDomain::Sprx:
    run_prefix(onpress_sprx_prefix);
    break;
  case toolbox::OnPressDomain::Plugins:
  case toolbox::OnPressDomain::PluginConfig:
    run_prefix(onpress_plugins_prefix);
    run_exact(onpress_plugins_exact);
    break;
  case toolbox::OnPressDomain::Cheats:
    run_prefix(onpress_cheats_prefix);
    break;
  case toolbox::OnPressDomain::Account:
    run_exact(onpress_account_exact);
    break;
  case toolbox::OnPressDomain::Progress:
    break;
  case toolbox::OnPressDomain::RemotePlay:
    run_exact(onpress_network_exact);
    break;
  case toolbox::OnPressDomain::PayloadCenter:
    run_exact(onpress_payload_center_exact);
    run_prefix(onpress_payload_center_prefix);
    run_exact(onpress_plugins_exact);
    run_prefix(onpress_payloads_prefix);
    break;
  case toolbox::OnPressDomain::Update:
    run_exact(onpress_update_exact);
    run_prefix(onpress_update_prefix);
    break;
  case toolbox::OnPressDomain::Connect:
    run_exact(onpress_connect_exact);
    run_prefix(onpress_connect_prefix);
    break;
  case toolbox::OnPressDomain::PassThrough:
  case toolbox::OnPressDomain::DynamicPlugin:
    break;
  }

  return result;
}

int OnPress_Hook(MonoObject *instance, MonoObject *element, MonoObject *event) {
  if (!shellui_hooks_are_ready())
    return call_original(instance, element, event);

  if (!instance || !element)
    return call_original(instance, element, event);

  const toolbox::OnPressDomain domain =
      toolbox::onpress_domain_for_page(g_ui.active_page);
  if (domain == toolbox::OnPressDomain::PassThrough)
    return call_original(instance, element, event);

  OnPressContext ctx;
  ctx.instance = instance;
  ctx.element = element;
  ctx.event = event;
  ctx.id = GetPropertyValue(element, "Id");
  ctx.value = GetPropertyValue(element, "Value");
  ctx.title = GetPropertyValue(element, "Title");

  if (PinLock::HandlePress(ctx.id))
    return 0;

  if (domain == toolbox::OnPressDomain::DynamicPlugin) {
    const auto dynamic_result = aniketos::shellui::dynamic_ui::dispatch_control(
        ctx.id, ctx.value);
    if (dynamic_result != aniketos::shellui::dynamic_ui::DispatchResult::NotOwned)
      return 0;
    return call_original(instance, element, event);
  }

  const OnPressResult result = dispatch_toolbox_press(domain, ctx);

  if (result == OnPressResult::Consumed) {
    if (ctx.dirty)
      settings_commit(ctx.reload_main, ctx.reload_util);
    return 0;
  }
  if (result == OnPressResult::Handled && ctx.dirty)
    settings_commit(ctx.reload_main, ctx.reload_util);

  return call_original(instance, element, event);
}
