/* Copyright (C) 2024 John Törnblom / OnionHEN */
#pragma once

#include <stddef.h>
#include <stdint.h>
#include <unistd.h>

#ifdef __cplusplus
extern "C" {
#endif

intptr_t elfldr_load(pid_t pid, uint8_t *elf);
intptr_t elfldr_payload_args(pid_t pid);
int elfldr_sanity_check(uint8_t *elf, size_t elf_size);
void *elfldr_buf_alloc(size_t size);
void elfldr_buf_free(void *p, size_t size);
int elfldr_read(int fd, uint8_t **elf, size_t *elf_size);
int elfldr_exec(pid_t pid, int stdio, uint8_t *elf);
pid_t elfldr_spawn(int stdio, char *const argv[], uint8_t *elf,
                   size_t elf_size);
int elfldr_set_procname(pid_t pid, const char *name);
int elfldr_raise_privileges(pid_t pid);

#ifdef __cplusplus
}
#endif
