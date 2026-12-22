#include "x5guard/psn_shield.hpp"

#include "aniketos_shell/rn_scripts/rn_reload.hpp"
#include "aniketos_ui/monotonic_clock.hpp"
#include "x5guard/diag.hpp"
#include "x5guard/dumper.hpp"
#include "x5guard/guard.hpp"
#include "x5guard/guard_banner.hpp"

#include <cstdint>
#include <string>

namespace X5Guard::PsnShield {

namespace {

const char *AppKey(const std::string &app) {
  static const char *const kApps[] = {
      "elysion",           "rnps-explore-hub",   "rnps-control-center",
      "rnps-profile",      "rnps-settings",      "rnps-trophy",
      "rnps-game-hub",     "rnps-library",       "rnps-media-gallery",
      "rnps-capture-menu", "rnps-agent-popupgui", "rnps-action-cards",
      "universal-checkout", "millennium-falcon", "millenniumfalcon",
      "rnps-notification-overlay", "rnps-system-modal-dialog",
      "SystemModalDialog", "monte-carlo", "igc-browse", "titlestore-preview",
      "service-hub-psplus", "gaming-lounge", "loginmgr"};
  for (const char *name : kApps)
    if (app.find(name) != std::string::npos)
      return name;
  return nullptr;
}

}

bool WantsApp(const std::string &app) { return AppKey(app) != nullptr; }

const char *InjectedScript() {
  static const char script[] =
#include "psn_shield_js.inc"
      ;
  return script;
}

std::string ScriptConfig(const std::string &app) {
  const bool overlay =
      app.find("rnps-notification-overlay") != std::string::npos;
  const char *key = AppKey(app);
  return std::string("globalThis.__x5guardPsn = {overlay: ") +
         (overlay ? "true" : "false") + ", app: '" + (key ? key : "") + "'};";
}

void Tick() {
  PlayPendingAlertSound();
  Dumper::ShowPendingBanner();
  static int64_t due_ms = 0;
  static bool done = false;
  if (done)
    return;
  const int64_t now = static_cast<int64_t>(AniketosUI::MonotonicMs());
  if (due_ms == 0) {
    due_ms = now + 4000;
    return;
  }
  if (now < due_ms)
    return;
  done = true;
  if (!Enabled(Shield::PsnBlocker))
    return;
  shellui_request_overlay_reload(0);
  Diag::Note(Diag::Kind::Other, "request NPXS40011 reload", true,
             std::string(), "PsnShield");
}

}
