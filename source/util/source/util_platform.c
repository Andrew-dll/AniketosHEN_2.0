#include "util_platform.h"

#include "cJSON.hpp"

#include <ctype.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <sys/sysctl.h>
#include <sys/user.h>
#include <unistd.h>

#include <ps5/kernel.h>

#ifndef SYS_dl_get_list
#define SYS_dl_get_list 0x217
#endif
#ifndef SYS_dl_get_info_2
#define SYS_dl_get_info_2 0x2cd
#endif

enum {
  PROC_SHARED_OBJECT_OFFSET = 0x3e8,
  SHARED_LIB_IMAGEBASE_OFFSET = 0x30,
  SHARED_LIB_EBOOT_IMAGEBASE_OFFSET = 0x38,
  MAX_PROCESS_ID = 9999,
};

static const size_t kDefaultMaxReadSize = 1024 * 1024;
static const size_t kMaxMetadataSize = 256 * 1024;
static const size_t kSfoHeaderSize = 20;
static const size_t kSfoEntrySize = 16;

int sceKernelGetProcessName(int pid, char *name);
int sceSystemServiceGetAppIdOfRunningBigApp(void);
int sceSystemServiceGetAppTitleId(int app_id, char *title_id);

typedef struct {
  uint32_t app_id;
  uint64_t reserved0;
  char title_id[14];
  char reserved1[0x3c];
} app_info_t;

int sceKernelGetAppInfo(int pid, app_info_t *info);

typedef struct {
  uint64_t reserved0;
  char version_str[0x1C];
  uint32_t version;
  uint64_t reserved1;
} OrbisKernelSwVersion;

int sceKernelGetProsperoSystemSwVersion(OrbisKernelSwVersion *version);

uint32_t util_system_fw_major(void) {
  OrbisKernelSwVersion software;
  memset(&software, 0, sizeof(software));
  if (sceKernelGetProsperoSystemSwVersion(&software) != 0) {
    return 0;
  }
  return software.version >> 16;
}

int util_file_read_alloc(const char *path, char **buf_out, size_t *size_out,
                         size_t max_size) {
  if (path == NULL || buf_out == NULL) {
    return -1;
  }
  *buf_out = NULL;
  if (size_out != NULL) {
    *size_out = 0;
  }
  if (max_size == 0) {
    max_size = kDefaultMaxReadSize;
  }

  FILE *fp = fopen(path, "rb");
  if (fp == NULL) {
    return -1;
  }
  if (fseek(fp, 0, SEEK_END) != 0) {
    fclose(fp);
    return -1;
  }
  const long file_size = ftell(fp);
  if (file_size <= 0 ||
      (max_size != (size_t)-1 && (size_t)file_size > max_size)) {
    fclose(fp);
    return -1;
  }
  if (fseek(fp, 0, SEEK_SET) != 0) {
    fclose(fp);
    return -1;
  }

  char *buf = (char *)calloc((size_t)file_size + 1, 1);
  if (buf == NULL) {
    fclose(fp);
    return -1;
  }
  size_t read_size = 0;
  while (read_size < (size_t)file_size) {
    const size_t chunk =
        fread(buf + read_size, 1, (size_t)file_size - read_size, fp);
    if (chunk == 0) {
      break;
    }
    read_size += chunk;
  }
  fclose(fp);
  if (read_size != (size_t)file_size) {
    free(buf);
    return -1;
  }
  buf[file_size] = '\0';
  *buf_out = buf;
  if (size_out != NULL) {
    *size_out = (size_t)file_size;
  }
  return 0;
}

static bool has_title_prefix(const char *title_id, const char *prefix) {
  return strncmp(title_id, prefix, 4) == 0;
}

void util_game_platform_from_title_id(const char *title_id, char *out,
                                      size_t out_size) {
  if (out == NULL || out_size == 0) {
    return;
  }
  out[0] = '\0';
  if (title_id == NULL) {
    return;
  }
  const char *platform = "unknown";
  if (has_title_prefix(title_id, "PPSA") ||
      has_title_prefix(title_id, "PCSA")) {
    platform = "ps5";
  } else if (has_title_prefix(title_id, "CUSA") ||
             has_title_prefix(title_id, "CUSB") ||
             has_title_prefix(title_id, "CUSC") ||
             has_title_prefix(title_id, "PCAS")) {
    platform = "ps4";
  }
  snprintf(out, out_size, "%s", platform);
}

static int extract_version_from_json(const char *json, size_t json_size,
                                     const char *const *keys,
                                     size_t key_count, char *out,
                                     size_t out_size) {
  if (json == NULL || out == NULL || out_size == 0) {
    return -1;
  }
  out[0] = '\0';
  const char *parse_end = NULL;
  cJSON *root = cJSON_ParseWithLengthOpts(json, json_size, &parse_end, 0);
  if (root == NULL) {
    return -1;
  }
  const char *const json_end = json + json_size;
  while (parse_end != NULL && parse_end < json_end &&
         isspace((unsigned char)*parse_end)) {
    ++parse_end;
  }
  if (parse_end != json_end) {
    cJSON_Delete(root);
    return -1;
  }
  if (!cJSON_IsObject(root)) {
    cJSON_Delete(root);
    return -1;
  }
  for (size_t i = 0; i < key_count; ++i) {
    cJSON *item = cJSON_GetObjectItemCaseSensitive(root, keys[i]);
    if (cJSON_IsString(item) && item->valuestring != NULL &&
        item->valuestring[0] != '\0') {
      snprintf(out, out_size, "%s", item->valuestring);
      cJSON_Delete(root);
      return 0;
    }
  }
  cJSON_Delete(root);
  return -1;
}

static int extract_sfo_string(const unsigned char *buffer, size_t buffer_size,
                              const char *key, char *out, size_t out_size) {
  if (buffer == NULL || key == NULL || out == NULL || out_size == 0 ||
      buffer_size < kSfoHeaderSize) {
    return -1;
  }
  if (buffer[0] != 0x00 || buffer[1] != 0x50 || buffer[2] != 0x53 ||
      buffer[3] != 0x46) {
    return -1;
  }
  uint32_t key_offset;
  uint32_t data_offset;
  uint32_t entry_count;
  memcpy(&key_offset, buffer + 8, sizeof(key_offset));
  memcpy(&data_offset, buffer + 12, sizeof(data_offset));
  memcpy(&entry_count, buffer + 16, sizeof(entry_count));
  if (key_offset >= buffer_size || data_offset >= buffer_size) {
    return -1;
  }

  const size_t key_length = strlen(key);
  for (uint32_t i = 0; i < entry_count; ++i) {
    const size_t index_offset =
        kSfoHeaderSize + (size_t)i * kSfoEntrySize;
    if (index_offset + kSfoEntrySize > key_offset) {
      break;
    }
    uint16_t key_name_offset;
    uint32_t param_length;
    uint32_t data_entry_offset;
    memcpy(&key_name_offset, buffer + index_offset, sizeof(key_name_offset));
    memcpy(&param_length, buffer + index_offset + 4, sizeof(param_length));
    memcpy(&data_entry_offset, buffer + index_offset + 12,
           sizeof(data_entry_offset));
    if (key_name_offset > buffer_size - key_offset) {
      continue;
    }
    const size_t key_start = (size_t)key_offset + key_name_offset;
    if (buffer_size - key_start <= key_length ||
        memcmp(buffer + key_start, key, key_length + 1) != 0) {
      continue;
    }
    if (data_entry_offset > buffer_size - data_offset) {
      return -1;
    }
    const size_t data_entry = (size_t)data_offset + data_entry_offset;
    if ((size_t)param_length > buffer_size - data_entry) {
      return -1;
    }
    size_t copy_len = param_length;
    if (copy_len >= out_size) {
      copy_len = out_size - 1;
    }
    memcpy(out, buffer + data_entry, copy_len);
    out[copy_len] = '\0';
    return out[0] != '\0' ? 0 : -1;
  }
  return -1;
}

static const char *const kPs5JsonVersionPaths[] = {
    "/system_data/priv/appmeta/%s/param.json",
    "/system_data/priv/appmeta/external/%s/param.json",
    "/system_ex/app/%s/sce_sys/param.json",
    "/user/appmeta/%s/param.json",
};

static const char *const kPs4SfoVersionPaths[] = {
    "/system_data/priv/appmeta/%s/param.sfo",
    "/system_data/priv/appmeta/external/%s/param.sfo",
    "/user/appmeta/%s/param.sfo",
};

static const char *const kPs5VersionKeys[] = {
    "contentVersion", "content_version", "titleVersion", "version", "APP_VER",
};

static int resolve_json_version(const char *path, char *out,
                                size_t out_size) {
  char *buf = NULL;
  size_t buf_size = 0;
  if (util_file_read_alloc(path, &buf, &buf_size, kMaxMetadataSize) < 0) {
    return -1;
  }
  const int result = extract_version_from_json(
      buf, buf_size, kPs5VersionKeys,
      sizeof(kPs5VersionKeys) / sizeof(kPs5VersionKeys[0]), out, out_size);
  free(buf);
  return result;
}

static int resolve_sfo_version(const char *path, char *out, size_t out_size) {
  char *buf = NULL;
  size_t buf_size = 0;
  if (util_file_read_alloc(path, &buf, &buf_size, kMaxMetadataSize) < 0) {
    return -1;
  }
  char version[32] = {0};
  char app_version[32] = {0};
  extract_sfo_string((const unsigned char *)buf, buf_size, "VERSION", version,
                     sizeof(version));
  extract_sfo_string((const unsigned char *)buf, buf_size, "APP_VER",
                     app_version, sizeof(app_version));
  free(buf);
  if (version[0] != '\0' && app_version[0] != '\0') {
    const double version_value = atof(version);
    const double app_version_value = atof(app_version);
    snprintf(out, out_size, "%s",
             version_value > app_version_value ? version : app_version);
    return 0;
  }
  if (app_version[0] != '\0') {
    snprintf(out, out_size, "%s", app_version);
    return 0;
  }
  if (version[0] != '\0') {
    snprintf(out, out_size, "%s", version);
    return 0;
  }
  return -1;
}

int util_resolve_game_version(const char *title_id, char *out, size_t out_size) {
  if (title_id == NULL || out == NULL || out_size == 0) {
    return -1;
  }
  out[0] = '\0';
  const bool is_ps5 = has_title_prefix(title_id, "PPSA") ||
                      has_title_prefix(title_id, "PCSA");
  const char *const *paths =
      is_ps5 ? kPs5JsonVersionPaths : kPs4SfoVersionPaths;
  const size_t path_count =
      is_ps5 ? sizeof(kPs5JsonVersionPaths) / sizeof(kPs5JsonVersionPaths[0])
             : sizeof(kPs4SfoVersionPaths) / sizeof(kPs4SfoVersionPaths[0]);

  for (size_t i = 0; i < path_count; ++i) {
    char path[256];
    const int written = snprintf(path, sizeof(path), paths[i], title_id);
    if (written < 0 || (size_t)written >= sizeof(path)) {
      continue;
    }
    const int result = is_ps5 ? resolve_json_version(path, out, out_size)
                              : resolve_sfo_version(path, out, out_size);
    if (result == 0) {
      return 0;
    }
  }
  return -1;
}

static int read_process_table(void **buf_out, size_t *buf_size_out) {
  if (buf_out == NULL || buf_size_out == NULL) {
    return -1;
  }
  *buf_out = NULL;
  *buf_size_out = 0;
  int mib[4] = {CTL_KERN, KERN_PROC, KERN_PROC_PROC, 0};
  size_t buf_size = 0;
  if (sysctl(mib, 4, NULL, &buf_size, NULL, 0) != 0 || buf_size == 0) {
    return -1;
  }
  void *buf = malloc(buf_size);
  if (buf == NULL) {
    return -1;
  }
  if (sysctl(mib, 4, buf, &buf_size, NULL, 0) != 0) {
    free(buf);
    return -1;
  }
  *buf_out = buf;
  *buf_size_out = buf_size;
  return 0;
}

static bool process_belongs_to_app(int pid, int appid, app_info_t *app_info) {
  memset(app_info, 0, sizeof(*app_info));
  return sceKernelGetAppInfo(pid, app_info) >= 0 &&
         (int)app_info->app_id == appid;
}

static void fill_bigapp_context(game_context_t *out, int pid,
                                const app_info_t *app_info,
                                const char *process_name) {
  out->pid = pid;
  if (out->title_id[0] == '\0' && app_info->title_id[0] != '\0') {
    snprintf(out->title_id, sizeof(out->title_id), "%.*s",
             (int)sizeof(app_info->title_id), app_info->title_id);
    util_game_platform_from_title_id(out->title_id, out->platform,
                                     sizeof(out->platform));
  }
  snprintf(out->process_name, sizeof(out->process_name), "%s", process_name);
  if (out->title_id[0] == '\0' ||
      util_resolve_game_version(out->title_id, out->version,
                                sizeof(out->version)) < 0) {
    snprintf(out->version, sizeof(out->version), "unknown");
  }
}

int util_get_running_bigapp(game_context_t *out) {
  if (out == NULL) {
    return -1;
  }
  memset(out, 0, sizeof(*out));
  out->pid = -1;

  const int appid = sceSystemServiceGetAppIdOfRunningBigApp();
  if (appid < 0) {
    return -1;
  }
  out->appid = appid;

  if (sceSystemServiceGetAppTitleId(appid, out->title_id) != 0) {
    out->title_id[0] = '\0';
  }
  out->title_id[sizeof(out->title_id) - 1] = '\0';
  util_game_platform_from_title_id(out->title_id, out->platform,
                                   sizeof(out->platform));

  void *proc_buf = NULL;
  size_t proc_buf_size = 0;
  if (read_process_table(&proc_buf, &proc_buf_size) == 0) {
    char *ptr = (char *)proc_buf;
    char *const end = ptr + proc_buf_size;
    while (ptr < end) {
      if ((size_t)(end - ptr) < sizeof(struct kinfo_proc)) {
        break;
      }
      const struct kinfo_proc *process = (const struct kinfo_proc *)ptr;
      if (process->ki_structsize <= 0 ||
          (size_t)process->ki_structsize > (size_t)(end - ptr)) {
        break;
      }
      const int pid = process->ki_pid;
      ptr += process->ki_structsize;
      app_info_t app_info;
      if (!process_belongs_to_app(pid, appid, &app_info)) {
        continue;
      }
      char process_name[64] = {0};
      if (sceKernelGetProcessName(pid, process_name) < 0) {
        continue;
      }
      process_name[sizeof(process_name) - 1] = '\0';
      if (strcmp(process->ki_comm, process_name) != 0) {
        continue;
      }
      free(proc_buf);
      fill_bigapp_context(out, pid, &app_info, process_name);
      return 0;
    }
    free(proc_buf);
  }

  for (int pid = 1; pid <= MAX_PROCESS_ID; ++pid) {
    app_info_t app_info;
    if (!process_belongs_to_app(pid, appid, &app_info)) {
      continue;
    }
    char process_name[64] = {0};
    if (sceKernelGetProcessName(pid, process_name) < 0) {
      process_name[0] = '\0';
    }
    process_name[sizeof(process_name) - 1] = '\0';
    fill_bigapp_context(out, pid, &app_info, process_name);
    return 0;
  }
  return -1;
}

static int find_eboot_imagebase(pid_t pid, const char *module_name,
                                util_module_info_t *out) {
  if (module_name == NULL || out == NULL) {
    return -1;
  }
  char process_name[64] = {0};
  sceKernelGetProcessName(pid, process_name);
  process_name[sizeof(process_name) - 1] = '\0';
  if (strcmp(module_name, "eboot") != 0 &&
      strcmp(module_name, "eboot.bin") != 0 &&
      strcmp(module_name, process_name) != 0) {
    return -1;
  }

  const intptr_t proc = (intptr_t)kernel_get_proc(pid);
  if (proc == 0) {
    return -1;
  }
  intptr_t shared_object = 0;
  if (kernel_copyout(proc + PROC_SHARED_OBJECT_OFFSET, &shared_object,
                     sizeof(shared_object)) < 0 ||
      shared_object == 0) {
    return -1;
  }
  intptr_t eboot = 0;
  if (kernel_copyout(shared_object, &eboot, sizeof(eboot)) < 0 || eboot == 0) {
    return -1;
  }
  uintptr_t imagebase = 0;
  if (kernel_copyout(eboot + SHARED_LIB_IMAGEBASE_OFFSET, &imagebase,
                     sizeof(imagebase)) < 0 ||
      imagebase == 0) {
    if (kernel_copyout(eboot + SHARED_LIB_EBOOT_IMAGEBASE_OFFSET, &imagebase,
                       sizeof(imagebase)) < 0 ||
        imagebase == 0) {
      return -1;
    }
  }

  memset(out, 0, sizeof(*out));
  snprintf(out->filename, sizeof(out->filename), "%s", module_name);
  snprintf(out->libname, sizeof(out->libname), "%s", module_name);
  out->handle = (uint64_t)eboot;
  out->sections[0].vaddr = imagebase;
  out->sections[0].prot = PROT_READ | PROT_EXEC;
  return 0;
}

static const char *path_basename(const char *path) {
  if (path == NULL || path[0] == '\0') {
    return "";
  }
  const char *const slash = strrchr(path, '/');
  return slash != NULL ? slash + 1 : path;
}

static bool module_name_matches(const util_module_info_t *mod,
                                const char *module_name) {
  if (mod == NULL || module_name == NULL) {
    return false;
  }
  return strcmp(mod->filename, module_name) == 0 ||
         strcmp(mod->libname, module_name) == 0 ||
         strcmp(path_basename(mod->sandboxed_path), module_name) == 0;
}

static int dynlib_find_module(pid_t pid, const char *module_name,
                              util_module_info_t *out) {
  memset(out, 0, sizeof(*out));
  size_t handle_count = 0;
  if (syscall(SYS_dl_get_list, pid, NULL, 0, &handle_count) < 0 ||
      handle_count == 0) {
    return -1;
  }
  const size_t capacity = handle_count;
  uintptr_t *handles = (uintptr_t *)calloc(capacity, sizeof(uintptr_t));
  if (handles == NULL) {
    return -1;
  }
  if (syscall(SYS_dl_get_list, pid, handles, capacity, &handle_count) < 0) {
    free(handles);
    return -1;
  }
  if (handle_count > capacity) {
    handle_count = capacity;
  }
  for (size_t i = 0; i < handle_count; ++i) {
    util_module_info_t info;
    memset(&info, 0, sizeof(info));
    if (syscall(SYS_dl_get_info_2, pid, 1, handles[i], &info) < 0) {
      continue;
    }
    if (module_name_matches(&info, module_name)) {
      *out = info;
      free(handles);
      return 0;
    }
  }
  free(handles);
  return -1;
}

int util_find_module(pid_t pid, const char *module_name,
                     util_module_info_t *out) {
  if (out == NULL) {
    return -1;
  }
  if (module_name == NULL) {
    memset(out, 0, sizeof(*out));
    return -1;
  }
  if (dynlib_find_module(pid, module_name, out) == 0) {
    return 0;
  }
  return find_eboot_imagebase(pid, module_name, out);
}

int util_find_module_in_app(int appid, const char *module_name, pid_t *pid_out,
                            util_module_info_t *out) {
  if (out == NULL) {
    return -1;
  }
  memset(out, 0, sizeof(*out));
  if (module_name == NULL) {
    return -1;
  }

  void *proc_buf = NULL;
  size_t proc_buf_size = 0;
  if (read_process_table(&proc_buf, &proc_buf_size) == 0) {
    char *ptr = (char *)proc_buf;
    char *const end = ptr + proc_buf_size;
    while (ptr < end) {
      if ((size_t)(end - ptr) < sizeof(struct kinfo_proc)) {
        break;
      }
      const struct kinfo_proc *process = (const struct kinfo_proc *)ptr;
      if (process->ki_structsize <= 0 ||
          (size_t)process->ki_structsize > (size_t)(end - ptr)) {
        break;
      }
      const int pid = process->ki_pid;
      ptr += process->ki_structsize;
      app_info_t app_info;
      if (!process_belongs_to_app(pid, appid, &app_info)) {
        continue;
      }
      if (util_find_module(pid, module_name, out) == 0) {
        if (pid_out != NULL) {
          *pid_out = pid;
        }
        free(proc_buf);
        return 0;
      }
    }
    free(proc_buf);
  }

  for (int pid = 1; pid <= MAX_PROCESS_ID; ++pid) {
    app_info_t app_info;
    if (!process_belongs_to_app(pid, appid, &app_info)) {
      continue;
    }
    if (util_find_module(pid, module_name, out) == 0) {
      if (pid_out != NULL) {
        *pid_out = pid;
      }
      return 0;
    }
  }
  memset(out, 0, sizeof(*out));
  return -1;
}
