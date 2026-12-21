#include "onpress.hpp"

#include "external_sprx_ui.hpp"
#include "settings_page_refresh.hpp"
#include "toolbox_i18n.hpp"

namespace {

OnPressResult external_sprx_control(OnPressContext &ctx) {
  const aniketos::shellui::external_sprx::DispatchResult result =
      aniketos::shellui::external_sprx::dispatch(ctx.id, ctx.value);
  if (!result.owned) {
    return OnPressResult::NotMine;
  }
  ctx.dirty = false;
  if (result.success) {
    return OnPressResult::Consumed;
  }
  aniketos::shellui::settings::refresh(ctx.instance);
  const std::string message =
      toolbox_i18n::format("sprx.operation_failed_fmt", result.id.c_str());
  notify("%s", message.c_str());
  return OnPressResult::Consumed;
}

const OnPressPrefixEntry kSprxPrefix[] = {
    {"id_external_sprx_", external_sprx_control},
};

}

const OnPressPrefixEntry *onpress_sprx_prefix(size_t *count) {
  *count = sizeof(kSprxPrefix) / sizeof(kSprxPrefix[0]);
  return kSprxPrefix;
}
