#pragma once

#include <aniketos/migrate.h>

#include <stdio.h>
#include <sys/types.h>

enum { kPathMax = 1024 };

static const char kTempSuffix[] = ".migrate.tmp";

typedef struct MigrateContext {
  const AniketosMigrateOptions *options;
  AniketosMigrateReport *report;
  unsigned char *buffer;
  unsigned long long fragment;
  unsigned long long alloc_needed;
  bool measure_only;
  bool over_limit;
  bool stop;
} MigrateContext;

void migrate_fail(MigrateContext *context, int error, const char *fmt, ...)
    __attribute__((format(printf, 3, 4)));

static inline bool migrate_failed(const MigrateContext *context) {
  return context->report->error != 0;
}

static inline bool migrate_join_path(char *out, size_t out_sz, const char *dir,
                                     const char *name) {
  const int n = snprintf(out, out_sz, "%s/%s", dir, name);
  return n > 0 && (size_t)n < out_sz;
}

bool migrate_write_all(int fd, const void *data, size_t size);

int migrate_open_temp(const char *temp, mode_t mode);

void migrate_measure_tree(MigrateContext *context);

void migrate_copy_tree(MigrateContext *context);

void migrate_config(MigrateContext *context);
