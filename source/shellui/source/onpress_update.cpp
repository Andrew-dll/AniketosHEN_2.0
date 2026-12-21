#include "onpress.hpp"

#include "settings_page_refresh.hpp"
#include "update_progress.hpp"
#include <aniketos/update_store.hpp>

#include <onion_cjson.hpp>

#include <cstdint>
#include <string>

extern "C" int sceSystemServiceRequestReboot(void);

namespace {

constexpr const char *kReleaseChannel = "stable";

bool enabled(const std::string &value) {
  return value == "1" || value == "true";
}

struct UpdateOperation {
  std::string state;
  std::uint32_t task_id = 0;
};

UpdateOperation parse_reply(const std::string &reply) {
  UpdateOperation operation;
  onion_cjson::Root root(reply);
  if (!root)
    return operation;
  operation.state = onion_cjson::string_item(root.get(), "state", "");
  operation.task_id = static_cast<std::uint32_t>(
      onion_cjson::int_item(root.get(), "task_id", 0));
  return operation;
}

bool started(const UpdateOperation &operation) {
  return operation.state == "started" ||
         operation.state == "already_running";
}

void start_update_job(bool download) {
  IPC_Client &ipc = IPC_Client::getInstance(true);
  std::string reply;
  const bool sent = download ? ipc.UpdateDownload(kReleaseChannel, reply)
                             : ipc.UpdateCheck(kReleaseChannel, reply);
  if (!sent) {
    notify("notify.update.failed");
    return;
  }
  const UpdateOperation operation = parse_reply(reply);
  if (started(operation)) {
    update_progress_show(operation.task_id);
    return;
  }
  notify("notify.update.busy");
}

OnPressResult auto_check(OnPressContext &ctx) {
  const bool value = enabled(ctx.value);
  if (value == g_settings.update_auto_check)
    return OnPressResult::EarlyReturn;
  g_settings.update_auto_check = value;
  ctx.reload_util = true;
  return OnPressResult::Handled;
}

OnPressResult check_now(OnPressContext &ctx) {
  ctx.dirty = false;
  start_update_job(false);
  return OnPressResult::Consumed;
}

OnPressResult download_update(OnPressContext &ctx) {
  ctx.dirty = false;
  start_update_job(true);
  return OnPressResult::Consumed;
}

OnPressResult reboot_to_apply(OnPressContext &ctx) {
  ctx.dirty = false;
  if (sceSystemServiceRequestReboot() != 0)
    notify("notify.update.reboot_failed");
  return OnPressResult::Consumed;
}

OnPressResult delete_update(OnPressContext &ctx) {
  ctx.dirty = false;
  if (aniketos::update::remove_downloaded_update())
    notify("notify.update.deleted");
  else
    notify("notify.update.delete_failed");
  aniketos::shellui::settings::refresh(ctx.instance);
  return OnPressResult::Consumed;
}

const OnPressExactEntry kExact[] = {
    {"id_update_auto_check", auto_check},
    {"id_update_check", check_now},
    {"id_update_download", download_update},
    {"id_update_reboot", reboot_to_apply},
    {"id_update_delete", delete_update},
};

}

const OnPressExactEntry *onpress_update_exact(size_t *count) {
  *count = sizeof(kExact) / sizeof(kExact[0]);
  return kExact;
}

const OnPressPrefixEntry *onpress_update_prefix(size_t *count) {
  *count = 0;
  return nullptr;
}
