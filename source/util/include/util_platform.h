#pragma once

#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>

#ifdef __cplusplus
extern "C" {
#endif

uint32_t util_system_fw_major(void);

int util_file_read_alloc(const char *path, char **buf_out, size_t *size_out,
                         size_t max_size);

typedef struct {
  int pid;
  int appid;
  char title_id[16];
  char version[32];
  char platform[16];
  char process_name[64];
} game_context_t;

void util_game_platform_from_title_id(const char *title_id, char *out,
                                      size_t out_size);

int util_resolve_game_version(const char *title_id, char *out, size_t out_size);

int util_get_running_bigapp(game_context_t *out);

#define UTIL_MODULE_INFO_NAME_LENGTH 128
#define UTIL_MODULE_INFO_SANDBOXED_PATH_LENGTH 1024
#define UTIL_MODULE_INFO_MAX_SECTIONS 4
#define UTIL_FINGERPRINT_LENGTH 20

typedef struct {
  uint64_t vaddr;
  uint64_t size;
  uint32_t prot;
} util_module_section_t;

typedef struct {
  char filename[UTIL_MODULE_INFO_NAME_LENGTH];
  uint64_t handle;
  uint8_t unknown0[32];
  uint64_t init;
  uint64_t fini;
  uint64_t eh_frame_hdr;
  uint64_t eh_frame_hdr_sz;
  uint64_t eh_frame;
  uint64_t eh_frame_sz;
  util_module_section_t sections[UTIL_MODULE_INFO_MAX_SECTIONS];
  uint8_t unknown7[1176];
  uint8_t fingerprint[UTIL_FINGERPRINT_LENGTH];
  uint32_t unknown8;
  char libname[UTIL_MODULE_INFO_NAME_LENGTH];
  uint32_t unknown9;
  char sandboxed_path[UTIL_MODULE_INFO_SANDBOXED_PATH_LENGTH];
  uint64_t sdk_version;
} util_module_info_t;

int util_find_module(pid_t pid, const char *module_name,
                     util_module_info_t *out);

int util_find_module_in_app(int appid, const char *module_name, pid_t *pid_out,
                            util_module_info_t *out);

#ifdef __cplusplus
}
#endif
