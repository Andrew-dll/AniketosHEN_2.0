/* Copyright (C) 2026 OnionHEN / LightningMods */

#include "bootstrap_migration.h"

#include "bootstrap_assets.h"
#include "bootstrap_safety.h"

#include <aniketos/distribution.h>
#include <aniketos/migrate.h>
#include <aniketos/notify.h>
#include <aniketos/settings.hpp>

#include <cstdio>
#include <cstring>

namespace {

bool config_loads(const char *path, void *) {
  aniketos::Settings parsed{};
  return aniketos::settings_load_file(path, &parsed);
}

} // namespace

void bootstrap_migrate_legacy_data(void) {
  if (aniketos_migrate_pending(ANIKETOS_DIST_LEGACY_DATA_ROOT,
                               ANIKETOS_DIST_DATA_ROOT) &&
      bootstrap_assets_write_notify_icon())
    aniketos_notify_rich(
        "notify.brand",
        "Copying your " ANIKETOS_DIST_LEGACY_NAME " files to "
        ANIKETOS_DIST_NAME ". This can take a few minutes; please wait.",
        ANIKETOS_NOTIFY_ICON_PATH, "download", "588193130");

  AniketosMigrateReport reports[2] = {};
  const aniketos_migrate_status status =
      aniketos_migrate_legacy_data(config_loads, nullptr, reports);
  const AniketosMigrateReport &report =
      reports[0].status == status ? reports[0] : reports[1];

  switch (status) {
  case ANIKETOS_MIGRATE_NO_LEGACY:
  case ANIKETOS_MIGRATE_ALREADY_DONE:
  case ANIKETOS_MIGRATE_BUSY:
  case ANIKETOS_MIGRATE_SKIPPED:
  case ANIKETOS_MIGRATE_COMPLETED:
    return;
  case ANIKETOS_MIGRATE_GAVE_UP:
    if (!report.final_attempt)
      return;
    break;
  case ANIKETOS_MIGRATE_FAILED:
  default:
    break;
  }

  const bool gave_up = status == ANIKETOS_MIGRATE_GAVE_UP;
  char body[768];
  std::snprintf(body, sizeof(body),
                "Import of " ANIKETOS_DIST_LEGACY_DATA_ROOT " %s (attempt %u of "
                "%u).\n"
                "detail: %s\nerrno: %d (%s)\n"
                "measured: %u files, %llu bytes; free: %llu bytes\n"
                "copied: %u files, %llu bytes; present: %u; skipped: %u; "
                "too large: %u\n",
                gave_up ? "given up" : "failed", report.attempt,
                ANIKETOS_MIGRATE_MAX_ATTEMPTS, report.detail, report.error,
                report.error ? std::strerror(report.error) : "-",
                report.files_to_copy, report.bytes_to_copy,
                report.bytes_available, report.files_copied,
                report.bytes_copied, report.files_present,
                report.entries_skipped, report.files_too_large);
  bootstrap_report(gave_up ? "migration-gave-up" : "migration-failed", body);
  if (gave_up)
    bootstrap_safety_notice(
        "Your " ANIKETOS_DIST_LEGACY_NAME " files could not be copied "
        "automatically and will not be tried again. Nothing was changed: "
        "they are still in " ANIKETOS_DIST_LEGACY_DATA_ROOT ".");
}
