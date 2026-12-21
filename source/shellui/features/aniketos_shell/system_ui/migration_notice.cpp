#include "aniketos_shell/system_ui/migration_notice.hpp"

#include "aniketos_shell/system_ui/system_dialogs.hpp"
#include "aniketos_theme/clock/shell_clock.hpp"
#include "aniketos_ui/home_scene.hpp"
#include "toolbox_i18n.hpp"
#include "x5guard/diag.hpp"

#include <aniketos/distribution.h>
#include <aniketos/fs.h>
#include <fcntl.h>
#include <unistd.h>

namespace MigrationNotice {
namespace {

constexpr const char *kMigrationMarkers[] = {
    ANIKETOS_DIST_USER_DATA_ROOT "/" ANIKETOS_DIST_MIGRATION_MARKER,
    ANIKETOS_DIST_DATA_ROOT "/" ANIKETOS_DIST_MIGRATION_MARKER,
};
constexpr const char *kSeenMarkerPath =
    ANIKETOS_DIST_USER_DATA_ROOT "/.migration_notice_seen";
constexpr int kHomeFramesBeforeShow = 240;
constexpr float kHomeVisibleOpacity = 0.95f;
constexpr int kMaxShowAttempts = 3;
constexpr int kPositiveButton = 0;

enum class State { Check, WaitForHome, Showing, Done };
State s_state = State::Check;
int s_home_frames = 0;
int s_show_attempts = 0;

bool hasMigrationMarker() {
  for (const char *marker : kMigrationMarkers) {
    if (if_exists(marker))
      return true;
  }
  return false;
}

bool showNotice() {
  X5Guard::Diag::Scope scope("MigrationNotice");
  SystemDialogs::AlertOptions notice;
  notice.title = toolbox_i18n::tr("migration_notice.title");
  notice.message = toolbox_i18n::tr("migration_notice.body");
  notice.positive = toolbox_i18n::tr("migration_notice.ok");
  return SystemDialogs::ShowAlert(notice);
}

void markNoticeSeen() {
  const int fd = open(kSeenMarkerPath, O_WRONLY | O_CREAT | O_TRUNC, 0644);
  if (fd >= 0)
    close(fd);
}

}

void Tick() {
  switch (s_state) {
  case State::Check:
    s_state = hasMigrationMarker() && !if_exists(kSeenMarkerPath)
                  ? State::WaitForHome
                  : State::Done;
    break;
  case State::WaitForHome: {
    float opacity = 0.0f;
    const bool home_visible = AniketosUI::HomeScene::Root() &&
                              ShellClock::GetNativeClockOpacity(&opacity) &&
                              opacity > kHomeVisibleOpacity;
    s_home_frames = home_visible ? s_home_frames + 1 : 0;
    if (s_home_frames < kHomeFramesBeforeShow)
      break;
    s_home_frames = 0;
    if (showNotice()) {
      s_state = State::Showing;
    } else if (++s_show_attempts >= kMaxShowAttempts) {
      s_state = State::Done;
      X5Guard::Diag::FeatureOff("MigrationNotice",
                                "alert not shown after 3 attempts");
    }
    break;
  }
  case State::Showing: {
    int button = -1;
    if (!SystemDialogs::PollAlert(&button))
      break;
    if (button == kPositiveButton)
      markNoticeSeen();
    s_state = State::Done;
    break;
  }
  case State::Done:
    break;
  }
}

}
