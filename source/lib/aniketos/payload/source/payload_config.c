#include <aniketos/payload_config.h>

#include <cJSON.hpp>
#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static bool config_filename(const char *path, char *out, size_t size) {
  if (!path || path[0] != '/')
    return false;
  const int length = snprintf(out, size, "%s.json", path);
  return length > 0 && (size_t)length < size;
}

static bool read_bounded_int(const cJSON *root, const char *key, int max, int *out) {
  const cJSON *value = cJSON_GetObjectItemCaseSensitive(root, key);
  if (!value)
    return true;
  if (!cJSON_IsNumber(value) || !(value->valuedouble >= 0) ||
      !(value->valuedouble <= max) ||
      value->valuedouble != (double)value->valueint)
    return false;
  *out = value->valueint;
  return true;
}

static const char *path_basename(const char *path) {
  if (!path)
    return "";
  const char *slash = strrchr(path, '/');
  return slash ? slash + 1 : path;
}

bool aniketos_payload_config_load(const char *path, AniketosPayloadConfig *out) {
  if (!out)
    return false;
  *out = (AniketosPayloadConfig){0};
  char filename[ANIKETOS_PAYLOAD_PATH_SIZE];
  if (!config_filename(path, filename, sizeof(filename)))
    return false;
  FILE *file = fopen(filename, "rb");
  if (!file)
    return errno == ENOENT;
  char buffer[4096];
  const size_t length = fread(buffer, 1, sizeof(buffer), file);
  const bool readable = !ferror(file) && length < sizeof(buffer);
  fclose(file);
  if (!readable || !length)
    return false;
  const char *end = NULL;
  cJSON *root = cJSON_ParseWithLengthOpts(buffer, length, &end, false);
  if (root) {
    while (end && end < buffer + length && isspace((unsigned char)*end))
      ++end;
  }
  AniketosPayloadConfig config = {0};
  bool valid = root && cJSON_IsObject(root) && end == buffer + length;
  if (valid) {
    const cJSON *version = cJSON_GetObjectItemCaseSensitive(root, "version");
    valid = cJSON_IsNumber(version) && version->valuedouble == 1 &&
            read_bounded_int(root, "priority", ANIKETOS_PAYLOAD_PRIORITY_MAX,
                             &config.priority) &&
            read_bounded_int(root, "delay_seconds", ANIKETOS_PAYLOAD_DELAY_MAX,
                             &config.delay_seconds);
  }
  cJSON_Delete(root);
  if (valid)
    *out = config;
  return valid;
}

bool aniketos_payload_config_save(const char *path, const AniketosPayloadConfig *config) {
  if (!config || config->priority < 0 ||
      config->priority > ANIKETOS_PAYLOAD_PRIORITY_MAX || config->delay_seconds < 0 ||
      config->delay_seconds > ANIKETOS_PAYLOAD_DELAY_MAX)
    return false;
  char filename[ANIKETOS_PAYLOAD_PATH_SIZE];
  if (!config_filename(path, filename, sizeof(filename)))
    return false;
  char temporary[ANIKETOS_PAYLOAD_PATH_SIZE + 16];
  const int temporary_length =
      snprintf(temporary, sizeof(temporary), "%s.tmp.XXXXXX", filename);
  if (temporary_length < 0 || (size_t)temporary_length >= sizeof(temporary))
    return false;

  cJSON *root = cJSON_CreateObject();
  if (!root)
    return false;
  const bool populated =
      cJSON_AddNumberToObject(root, "version", 1) != NULL &&
      cJSON_AddNumberToObject(root, "priority", config->priority) != NULL &&
      cJSON_AddNumberToObject(root, "delay_seconds", config->delay_seconds) != NULL;
  char *json = populated ? cJSON_Print(root) : NULL;
  cJSON_Delete(root);
  if (!json)
    return false;

  const int fd = mkstemp(temporary);
  if (fd < 0) {
    cJSON_free(json);
    return false;
  }
  const size_t length = strlen(json);
  size_t written = 0;
  while (written < length) {
    const ssize_t result = write(fd, json + written, length - written);
    if (result < 0 && errno == EINTR)
      continue;
    if (result <= 0)
      break;
    written += (size_t)result;
  }
  bool ok = written == length && fsync(fd) == 0;
  if (close(fd) != 0)
    ok = false;
  if (ok)
    ok = rename(temporary, filename) == 0;
  if (!ok)
    unlink(temporary);
  cJSON_free(json);
  return ok;
}

int aniketos_payload_compare(int priority_a, const char *path_a,
                          int priority_b, const char *path_b) {
  if (priority_a != priority_b)
    return priority_a > priority_b ? -1 : 1;
  char canonical_a[ANIKETOS_PAYLOAD_PATH_SIZE];
  char canonical_b[ANIKETOS_PAYLOAD_PATH_SIZE];
  if (aniketos_payload_canonical_path(path_a, canonical_a, sizeof(canonical_a)))
    path_a = canonical_a;
  if (aniketos_payload_canonical_path(path_b, canonical_b, sizeof(canonical_b)))
    path_b = canonical_b;
  const int name_order = strcmp(path_basename(path_a), path_basename(path_b));
  if (name_order != 0)
    return name_order;
  return strcmp(path_a ? path_a : "", path_b ? path_b : "");
}
