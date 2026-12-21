#include "migrate_internal.h"

#include <aniketos/distribution.h>

#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

enum { kConfigMaxBytes = 256 * 1024 };

static const char kLegacyOptionsKey[] = "show_onionhen_options";
static const char kOptionsKey[] = "show_aniketoshen_options";
static const char kLegacyOptionsComment[] =
    "# show_onionhen_options adds OnionHEN entries to the game options menu.";
static const char kOptionsComment[] =
    "# show_aniketoshen_options adds " ANIKETOS_DIST_NAME
    " entries to the game options menu.";

static size_t skip_blanks(const char *line, size_t length) {
  size_t i = 0;
  while (i < length && (line[i] == ' ' || line[i] == '\t'))
    ++i;
  return i;
}

static bool line_equals(const char *line, size_t length, const char *text) {
  return length == strlen(text) && memcmp(line, text, length) == 0;
}

static bool line_assigns(const char *line, size_t length, const char *key,
                         size_t *key_offset) {
  const size_t key_length = strlen(key);
  const size_t start = skip_blanks(line, length);
  if (length - start < key_length ||
      memcmp(line + start, key, key_length) != 0)
    return false;
  size_t end = start + key_length;
  end += skip_blanks(line + end, length - end);
  if (end >= length || line[end] != '=')
    return false;
  if (key_offset)
    *key_offset = start;
  return true;
}

static bool line_is_section(const char *line, size_t length, const char *name) {
  const size_t start = skip_blanks(line, length);
  const size_t name_length = strlen(name);
  return length - start >= name_length + 2 && line[start] == '[' &&
         memcmp(line + start + 1, name, name_length) == 0 &&
         line[start + 1 + name_length] == ']';
}

static bool line_starts_section(const char *line, size_t length) {
  const size_t start = skip_blanks(line, length);
  return start < length && line[start] == '[';
}

typedef struct ConfigLine {
  const char *text;
  size_t length;
  size_t raw;
} ConfigLine;

static ConfigLine next_line(const char *in, size_t in_len, size_t offset) {
  ConfigLine line = {in + offset, 0, 0};
  const char *end = memchr(in + offset, '\n', in_len - offset);
  line.raw = end ? (size_t)(end - (in + offset)) + 1 : in_len - offset;
  line.length = end ? line.raw - 1 : line.raw;
  if (line.length > 0 && line.text[line.length - 1] == '\r')
    --line.length;
  return line;
}

static void append_text(char *buffer, size_t *used, const char *text,
                        size_t length) {
  memcpy(buffer + *used, text, length);
  *used += length;
}

bool aniketos_migrate_config_text(const char *in, size_t in_len, char **out,
                                  size_t *out_len) {
  if (!out || !out_len || (!in && in_len > 0))
    return false;

  bool in_game_menu = false;
  bool has_current_key = false;
  size_t renames = 0;
  for (size_t offset = 0; offset < in_len;) {
    const ConfigLine line = next_line(in, in_len, offset);
    if (line_starts_section(line.text, line.length))
      in_game_menu = line_is_section(line.text, line.length, "game_menu");
    else if (in_game_menu &&
             line_assigns(line.text, line.length, kOptionsKey, NULL))
      has_current_key = true;
    else if (in_game_menu &&
             line_assigns(line.text, line.length, kLegacyOptionsKey, NULL))
      ++renames;
    else if (line_equals(line.text, line.length, kLegacyOptionsComment))
      ++renames;
    offset += line.raw;
  }

  const size_t growth = sizeof(kOptionsComment) + sizeof(kOptionsKey);
  char *buffer = malloc(in_len + renames * growth + 1);
  if (!buffer)
    return false;

  size_t used = 0;
  in_game_menu = false;
  for (size_t offset = 0; offset < in_len;) {
    const ConfigLine line = next_line(in, in_len, offset);
    size_t key_offset = 0;
    if (line_starts_section(line.text, line.length))
      in_game_menu = line_is_section(line.text, line.length, "game_menu");

    if (!has_current_key && in_game_menu &&
        line_assigns(line.text, line.length, kLegacyOptionsKey, &key_offset)) {
      const size_t tail = key_offset + strlen(kLegacyOptionsKey);
      append_text(buffer, &used, line.text, key_offset);
      append_text(buffer, &used, kOptionsKey, strlen(kOptionsKey));
      append_text(buffer, &used, line.text + tail, line.length - tail);
    } else if (!has_current_key &&
               line_equals(line.text, line.length, kLegacyOptionsComment)) {
      append_text(buffer, &used, kOptionsComment, strlen(kOptionsComment));
    } else {
      append_text(buffer, &used, line.text, line.length);
    }
    append_text(buffer, &used, line.text + line.length, line.raw - line.length);
    offset += line.raw;
  }
  buffer[used] = '\0';
  *out = buffer;
  *out_len = used;
  return true;
}

static void config_failed(MigrateContext *context, int error,
                          const char *action) {
  context->report->config = ANIKETOS_MIGRATE_CONFIG_FAILED;
  migrate_fail(context, error, "cannot %s %s", action,
               ANIKETOS_DIST_CONFIG_NAME);
}

static char *read_config(MigrateContext *context, const char *source,
                         size_t *text_length) {
  const int fd = open(source, O_RDONLY | O_NOFOLLOW);
  if (fd < 0) {
    config_failed(context, errno, "read");
    return NULL;
  }
  char *text = malloc((size_t)kConfigMaxBytes + 1);
  if (!text) {
    close(fd);
    config_failed(context, ENOMEM, "read");
    return NULL;
  }
  size_t length = 0;
  int read_error = 0;
  while (read_error == 0 && length <= (size_t)kConfigMaxBytes) {
    const ssize_t got =
        read(fd, text + length, (size_t)kConfigMaxBytes + 1 - length);
    if (got < 0) {
      if (errno == EINTR)
        continue;
      read_error = errno;
      break;
    }
    if (got == 0)
      break;
    length += (size_t)got;
  }
  close(fd);
  if (read_error != 0) {
    free(text);
    config_failed(context, read_error, "read");
    return NULL;
  }
  if (length > (size_t)kConfigMaxBytes || memchr(text, '\0', length) != NULL) {
    free(text);
    context->report->config = ANIKETOS_MIGRATE_CONFIG_REJECTED;
    return NULL;
  }
  *text_length = length;
  return text;
}

static bool write_temp(MigrateContext *context, const char *temp,
                       const char *text, size_t length) {
  const int fd = migrate_open_temp(temp, 0666);
  if (fd < 0) {
    config_failed(context, errno, "create");
    return false;
  }
  int error = 0;
  if (!migrate_write_all(fd, text, length) || fsync(fd) != 0)
    error = errno;
  if (close(fd) != 0 && error == 0)
    error = errno;
  if (error != 0) {
    unlink(temp);
    config_failed(context, error, "write");
    return false;
  }
  return true;
}

void migrate_config(MigrateContext *context) {
  const AniketosMigrateOptions *options = context->options;
  AniketosMigrateReport *report = context->report;
  char source[kPathMax], destination[kPathMax], temp[kPathMax];
  if (!migrate_join_path(source, sizeof(source), options->legacy_root,
                         ANIKETOS_DIST_CONFIG_NAME) ||
      !migrate_join_path(destination, sizeof(destination), options->target_root,
                         ANIKETOS_DIST_CONFIG_NAME)) {
    report->config = ANIKETOS_MIGRATE_CONFIG_REJECTED;
    return;
  }
  const int temp_length =
      snprintf(temp, sizeof(temp), "%s%s", destination, kTempSuffix);
  if (temp_length < 0 || (size_t)temp_length >= sizeof(temp)) {
    report->config = ANIKETOS_MIGRATE_CONFIG_REJECTED;
    return;
  }

  struct stat st;
  if (lstat(destination, &st) == 0) {
    report->config = ANIKETOS_MIGRATE_CONFIG_KEPT_EXISTING;
    return;
  }
  if (lstat(source, &st) != 0) {
    if (errno == ENOENT)
      report->config = ANIKETOS_MIGRATE_CONFIG_NONE;
    else
      config_failed(context, errno, "inspect");
    return;
  }
  if (!S_ISREG(st.st_mode) || st.st_size < 0 ||
      st.st_size > (off_t)kConfigMaxBytes) {
    report->config = ANIKETOS_MIGRATE_CONFIG_REJECTED;
    return;
  }

  size_t length = 0;
  char *text = read_config(context, source, &length);
  if (!text)
    return;

  char *converted = NULL;
  size_t converted_length = 0;
  const bool ok_text =
      aniketos_migrate_config_text(text, length, &converted, &converted_length);
  free(text);
  if (!ok_text) {
    config_failed(context, ENOMEM, "convert");
    return;
  }

  const bool written = write_temp(context, temp, converted, converted_length);
  free(converted);
  if (!written)
    return;

  if (options->validate_config &&
      !options->validate_config(temp, options->validate_user)) {
    unlink(temp);
    report->config = ANIKETOS_MIGRATE_CONFIG_REJECTED;
    return;
  }
  if (rename(temp, destination) != 0) {
    const int error = errno;
    unlink(temp);
    config_failed(context, error, "store");
    return;
  }
  report->config = ANIKETOS_MIGRATE_CONFIG_MIGRATED;
}
