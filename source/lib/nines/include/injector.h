#pragma once

#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
#include <sys/mman.h>
#include <sys/types.h>

#include <aniketos/inject_stage.h>

#include "elfldr.h"
#include "nid.h"
#include "proc.h"
#include "ps5/mdbg.h"
#include "ps5/nid.h"
#include "pt.h"
#include "ucred.h"

typedef struct {
    int (*sceKernelDebugOutText)(int channel, const char *msg);
    int (*elf_main)(void *payload_args);
    void *payload_args;
    int (*pthread_create_ptr)(pthread_t *, const pthread_attr_t *,
                              void *(*)(void *), void *);
} SCEFunctions;

extern int attached;
extern SCEFunctions sce_functions;

int stager(SCEFunctions *functions);
uint32_t get_shellcode_size(void);
int inject_elf(struct proc *proc, void *elf, aniketos_inject_stage *stage_out);
int create_remote_thread(pid_t pid, uintptr_t target_address, uintptr_t parameters);
module_info_t *load_remote_library(pid_t pid, const char *library_path, const char *library_name);
void init_remote_function_pointers(pid_t pid);
