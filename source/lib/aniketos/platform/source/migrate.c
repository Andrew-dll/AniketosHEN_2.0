#include "migrate_internal.h"

#include <aniketos/distribution.h>
#include <aniketos/fs.h>
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <time.h>
#include <unistd.h>

enum { kLogMaxBytes = 64 * 1024 };

static const unsigned long long kDefaultFragment = 32ull * 1024ull;

const char *aniketos_migrate_status_name(aniketos_migrate_status status) {
  switch (status) {
  case ANIKETOS_MIGRATE_NO_LEGACY:
    return "no-legacy-data";
  case ANIKETOS_MIGRATE_ALREADY_DONE:
    return "already-done";
  case ANIKETOS_MIGRATE_COMPLETED:
    return "completed";
  case ANIKETOS_MIGRATE_BUSY:
    return "busy";
  case ANIKETOS_MIGRATE_GAVE_UP:
    return "gave-up";
  case ANIKETOS_MIGRATE_SKIPPED:
    return "skipped";
  case ANIKETOS_MIGRATE_FAILED:
  default:
    return "failed";
  }
}

static int severity(aniketos_migrate_status status) {
  switch (status) {
  case ANIKETOS_MIGRATE_NO_LEGACY:
    return 0;
  case ANIKETOS_MIGRATE_ALREADY_DONE:
    return 1;
  case ANIKETOS_MIGRATE_SKIPPED:
    return 2;
  case ANIKETOS_MIGRATE_BUSY:
    return 3;
  case ANIKETOS_MIGRATE_COMPLETED:
    return 4;
  case ANIKETOS_MIGRATE_GAVE_UP:
    return 5;
  case ANIKETOS_MIGRATE_FAILED:
  default:
    return 6;
  }
}

const char *
aniketos_migrate_config_status_name(aniketos_migrate_config_status status) {
  switch (status) {
  case ANIKETOS_MIGRATE_CONFIG_NONE:
    return "none";
  case ANIKETOS_MIGRATE_CONFIG_KEPT_EXISTING:
    return "kept-existing";
  case ANIKETOS_MIGRATE_CONFIG_MIGRATED:
    return "migrated";
  case ANIKETOS_MIGRATE_CONFIG_REJECTED:
    return "rejected";
  case ANIKETOS_MIGRATE_CONFIG_FAILED:
  default:
    return "failed";
  }
}

void migrate_fail(MigrateContext *context, int error, const char *fmt, ...) {
  AniketosMigrateReport *report = context->report;
  if (error == ENOSPC || error == EROFS || error == EIO
#ifdef EDQUOT
      || error == EDQUOT
#endif
  )
    context->stop = true;
  if (report->error != 0 || report->detail[0] != '\0')
    return;
  report->error = error ? error : EIO;
  va_list args;
  va_start(args, fmt);
  vsnprintf(report->detail, sizeof(report->detail), fmt, args);
  va_end(args);
}

static size_t format_summary(char *out, size_t out_sz,
                             const AniketosMigrateOptions *options,
                             const AniketosMigrateReport *report) {
  const int n = snprintf(
      out, out_sz,
      "time=%lld status=%s attempt=%u from=%s config=%s files_copied=%u "
      "files_present=%u skipped=%u too_large=%u dirs_created=%u bytes=%llu "
      "to_copy=%u/%llu available=%llu%s%s%s%s\n",
      (long long)time(NULL), aniketos_migrate_status_name(report->status),
      report->attempt, options->legacy_root,
      aniketos_migrate_config_status_name(report->config), report->files_copied,
      report->files_present, report->entries_skipped, report->files_too_large,
      report->directories_created, report->bytes_copied, report->files_to_copy,
      report->bytes_to_copy, report->bytes_available,
      report->error ? " error=\"" : "",
      report->error ? strerror(report->error) : "",
      report->error ? "\" detail=" : "",
      report->error ? report->detail : "");
  if (n <= 0)
    return 0;
  return (size_t)n < out_sz ? (size_t)n : out_sz - 1;
}

static void append_log(const AniketosMigrateOptions *options,
                       const AniketosMigrateReport *report) {
  char path[kPathMax], line[768];
  if (!migrate_join_path(path, sizeof(path), options->target_root,
                         ANIKETOS_DIST_MIGRATION_LOG))
    return;
  const size_t length = format_summary(line, sizeof(line), options, report);
  if (length == 0)
    return;

  struct stat st;
  int flags = O_WRONLY | O_CREAT | O_APPEND | O_NOFOLLOW;
  if (lstat(path, &st) == 0) {
    if (!S_ISREG(st.st_mode))
      return;
    if (st.st_size > (off_t)kLogMaxBytes)
      flags |= O_TRUNC;
  }
  const int fd = open(path, flags, 0666);
  if (fd < 0)
    return;
  (void)migrate_write_all(fd, line, length);
  close(fd);
}

static bool valid_root(const char *path) {
  const size_t length = path ? strlen(path) : 0;
  return length > 1 && length < kPathMax / 2 && path[0] == '/' &&
         path[length - 1] != '/';
}

static bool is_inside(const char *path, const char *root) {
  const size_t length = strlen(root);
  return strncmp(path, root, length) == 0 &&
         (path[length] == '\0' || path[length] == '/');
}

enum { kLockBusy = -1, kLockUnavailable = -2 };

static int lock_root(const char *target_root) {
  char path[kPathMax];
  if (!migrate_join_path(path, sizeof(path), target_root,
                         ANIKETOS_MIGRATE_LOCK_NAME))
    return kLockUnavailable;
  const int fd = open(path, O_RDWR | O_CREAT | O_NOFOLLOW, 0600);
  if (fd < 0)
    return kLockUnavailable;
  for (;;) {
    if (flock(fd, LOCK_EX | LOCK_NB) == 0)
      return fd;
    if (errno != EINTR)
      break;
  }
  const int error = errno;
  close(fd);
  if (error == EWOULDBLOCK || error == EAGAIN)
    return kLockBusy;
  return kLockUnavailable;
}

static unsigned read_attempts(const char *path) {
  const int fd = open(path, O_RDONLY | O_NOFOLLOW);
  if (fd < 0)
    return 0;
  char text[16] = {0};
  ssize_t length;
  do {
    length = read(fd, text, sizeof(text) - 1);
  } while (length < 0 && errno == EINTR);
  close(fd);
  unsigned value = 0;
  for (ssize_t i = 0; i < length && text[i] >= '0' && text[i] <= '9'; ++i)
    value = value < 1000 ? value * 10 + (unsigned)(text[i] - '0') : value;
  return length < 0 || (length > 0 && value == 0) ? 1 : value;
}

static bool write_attempts(const char *path, unsigned attempts) {
  char text[16];
  const int n = snprintf(text, sizeof(text), "%u\n", attempts);
  return n > 0 && (size_t)n < sizeof(text) &&
         write_file_atomic(path, text, (size_t)n);
}

static bool measure_and_check_space(MigrateContext *context,
                                    const char *attempts_path) {
  const AniketosMigrateOptions *options = context->options;
  AniketosMigrateReport *report = context->report;

  struct statvfs vfs;
  const bool have_vfs = statvfs(options->target_root, &vfs) == 0;
  const unsigned long long unit =
      !have_vfs ? 0 : vfs.f_frsize ? vfs.f_frsize : vfs.f_bsize;
  context->fragment =
      unit < 512 || unit > 1024ull * 1024ull ? kDefaultFragment : unit;
  migrate_measure_tree(context);

  if (context->over_limit) {
    report->status = ANIKETOS_MIGRATE_GAVE_UP;
    report->final_attempt = true;
    snprintf(report->detail, sizeof(report->detail),
             "too large to import: more than %u files or %llu MiB",
             ANIKETOS_MIGRATE_MAX_FILES,
             ANIKETOS_MIGRATE_MAX_BYTES / (1024ull * 1024ull));
    (void)write_attempts(attempts_path, ANIKETOS_MIGRATE_MAX_ATTEMPTS);
    return false;
  }

  if (have_vfs) {
    const unsigned long long available =
        (unsigned long long)vfs.f_bavail * unit;
    const unsigned long long reserve =
        options->reserve_bytes ? options->reserve_bytes
                               : ANIKETOS_MIGRATE_DEFAULT_RESERVE_BYTES;
    report->bytes_available = available;
    if (context->alloc_needed > 0 &&
        available < context->alloc_needed + reserve)
      migrate_fail(context, ENOSPC, "need %llu bytes free, %llu available",
                   context->alloc_needed + reserve, available);
  }
  return !migrate_failed(context);
}

static void write_marker(MigrateContext *context, const char *marker) {
  AniketosMigrateReport *report = context->report;
  char summary[768];
  report->status = ANIKETOS_MIGRATE_COMPLETED;
  const size_t length =
      format_summary(summary, sizeof(summary), context->options, report);
  if (!write_file_atomic(marker, summary, length)) {
    report->status = ANIKETOS_MIGRATE_FAILED;
    migrate_fail(context, errno, "cannot write %s",
                 ANIKETOS_DIST_MIGRATION_MARKER);
  }
}

static void run_attempt(MigrateContext *context, const char *marker,
                        const char *attempts_path) {
  AniketosMigrateReport *report = context->report;
  if (!migrate_failed(context)) {
    const unsigned previous = read_attempts(attempts_path);
    if (previous >= ANIKETOS_MIGRATE_MAX_ATTEMPTS) {
      report->status = ANIKETOS_MIGRATE_GAVE_UP;
      report->attempt = previous;
      return;
    }
    report->attempt = previous + 1;
    if (!write_attempts(attempts_path, report->attempt))
      migrate_fail(context, errno ? errno : EIO, "cannot write %s",
                   ANIKETOS_MIGRATE_ATTEMPTS_NAME);
  }

  if (!migrate_failed(context) &&
      measure_and_check_space(context, attempts_path)) {
    migrate_config(context);
    if (!migrate_failed(context))
      migrate_copy_tree(context);
    if (!migrate_failed(context))
      write_marker(context, marker);
  }

  if (report->status == ANIKETOS_MIGRATE_COMPLETED) {
    unlink(attempts_path);
  } else if (report->attempt >= ANIKETOS_MIGRATE_MAX_ATTEMPTS) {
    report->status = ANIKETOS_MIGRATE_GAVE_UP;
    report->final_attempt = true;
  }

  append_log(context->options, report);
}

aniketos_migrate_status
aniketos_migrate_legacy_root(const AniketosMigrateOptions *options,
                             AniketosMigrateReport *report) {
  AniketosMigrateReport local;
  if (!report)
    report = &local;
  memset(report, 0, sizeof(*report));
  report->status = ANIKETOS_MIGRATE_FAILED;

  MigrateContext context = {.options = options, .report = report};
  if (!options || !valid_root(options->legacy_root) ||
      !valid_root(options->target_root) ||
      is_inside(options->legacy_root, options->target_root) ||
      is_inside(options->target_root, options->legacy_root)) {
    migrate_fail(&context, EINVAL, "invalid migration roots");
    return report->status;
  }

  char marker[kPathMax], attempts_path[kPathMax];
  struct stat st;
  if (!migrate_join_path(marker, sizeof(marker), options->target_root,
                         ANIKETOS_DIST_MIGRATION_MARKER) ||
      !migrate_join_path(attempts_path, sizeof(attempts_path),
                         options->target_root, ANIKETOS_MIGRATE_ATTEMPTS_NAME)) {
    migrate_fail(&context, ENAMETOOLONG, "invalid migration roots");
    return report->status;
  }
  if (lstat(marker, &st) == 0 && S_ISREG(st.st_mode)) {
    report->status = ANIKETOS_MIGRATE_ALREADY_DONE;
    return report->status;
  }

  if (lstat(options->legacy_root, &st) != 0 || !S_ISDIR(st.st_mode)) {
    report->status = ANIKETOS_MIGRATE_NO_LEGACY;
    return report->status;
  }

  if (mkdir(options->target_root, 0777) != 0 && errno != EEXIST) {
    migrate_fail(&context, errno, "cannot create %s", options->target_root);
  } else if (lstat(options->target_root, &st) != 0 || !S_ISDIR(st.st_mode)) {
    migrate_fail(&context, ENOTDIR, "%s is not a directory",
                 options->target_root);
  }

  const int lock = migrate_failed(&context) ? kLockUnavailable
                                            : lock_root(options->target_root);
  if (lock == kLockBusy) {
    report->status = ANIKETOS_MIGRATE_BUSY;
    return report->status;
  }

  run_attempt(&context, marker, attempts_path);
  if (lock >= 0)
    close(lock);
  return report->status;
}

bool aniketos_migrate_pending(const char *legacy_root, const char *target_root) {
  char marker[kPathMax], attempts[kPathMax];
  struct stat st;
  if (!valid_root(legacy_root) || !valid_root(target_root) ||
      is_inside(legacy_root, target_root) ||
      is_inside(target_root, legacy_root) ||
      !migrate_join_path(marker, sizeof(marker), target_root,
                         ANIKETOS_DIST_MIGRATION_MARKER) ||
      !migrate_join_path(attempts, sizeof(attempts), target_root,
                         ANIKETOS_MIGRATE_ATTEMPTS_NAME))
    return false;
  if (lstat(marker, &st) == 0 && S_ISREG(st.st_mode))
    return false;
  if (lstat(legacy_root, &st) != 0 || !S_ISDIR(st.st_mode))
    return false;
  return read_attempts(attempts) < ANIKETOS_MIGRATE_MAX_ATTEMPTS;
}

aniketos_migrate_status
aniketos_migrate_legacy_data(aniketos_migrate_validate_fn validate_config,
                             void *validate_user,
                             AniketosMigrateReport reports[2]) {
  static const char *const kRoots[2][2] = {
      {ANIKETOS_DIST_LEGACY_DATA_ROOT, ANIKETOS_DIST_DATA_ROOT},
      {ANIKETOS_DIST_LEGACY_USER_DATA_ROOT, ANIKETOS_DIST_USER_DATA_ROOT},
  };
  AniketosMigrateReport local[2];
  if (!reports)
    reports = local;

  aniketos_migrate_status worst = ANIKETOS_MIGRATE_NO_LEGACY;
  for (size_t i = 0; i < 2; ++i) {
    aniketos_migrate_status status;
    if (i > 0 && worst != ANIKETOS_MIGRATE_NO_LEGACY &&
        worst != ANIKETOS_MIGRATE_ALREADY_DONE &&
        worst != ANIKETOS_MIGRATE_COMPLETED) {
      memset(&reports[i], 0, sizeof(reports[i]));
      reports[i].status = status = ANIKETOS_MIGRATE_SKIPPED;
    } else {
      const AniketosMigrateOptions options = {
          .legacy_root = kRoots[i][0],
          .target_root = kRoots[i][1],
          .validate_config = validate_config,
          .validate_user = validate_user,
      };
      status = aniketos_migrate_legacy_root(&options, &reports[i]);
    }
    if (severity(status) > severity(worst))
      worst = status;
  }
  return worst;
}
