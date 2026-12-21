#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>

#ifdef __cplusplus
extern "C" {
#endif

#ifndef ELFLDR_REMOTE_PORT
#define ELFLDR_REMOTE_PORT 9021
#endif

#ifndef ANIKETOS_ELFLDR_PORT
#define ANIKETOS_ELFLDR_PORT 9020
#endif

#define ANIKETOS_ELFLDR_PING "onion:ping"
#define ANIKETOS_ELFLDR_PONG "OK onion_elfldr 9020\n"

bool elfldr_remote_available_on(uint16_t port);
bool elfldr_remote_aniketos_available(void);
bool elfldr_remote_available(void);

bool elfldr_remote_send_bytes_to(uint16_t port, const uint8_t *elf,
                                 size_t size);

pid_t elfldr_remote_aniketos_write_and_launch_get_pid(const char *abs_path,
                                                      const uint8_t *elf,
                                                      size_t size);

pid_t elfldr_remote_aniketos_launch_file_get_pid(const char *abs_path,
                                                 const char *args);

pid_t elfldr_remote_aniketos_write_and_launch_get_pid_with_args(
    const char *abs_path, const uint8_t *elf, size_t size, const char *args);

#ifdef __cplusplus
}
#endif
