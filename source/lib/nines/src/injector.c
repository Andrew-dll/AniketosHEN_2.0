#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include <unistd.h>

#include "../include/injector.h"
#include <ps5/kernel.h>

int attached = false;
SCEFunctions sce_functions = {0};

static intptr_t remote_malloc = 0;
static intptr_t remote_pthread_create = 0;

int __attribute__((section(".stager_shellcode$1"))) stager(SCEFunctions *functions)
{
    pthread_t thread;

    functions->pthread_create_ptr(&thread, 0,
                                  (void *(*)(void *))functions->elf_main,
                                  functions->payload_args);

    asm("int3");

    return 0;
}

static int __attribute__((section(".stager_shellcode$2"))) stager_end(void)
{
    return 0;
}

uint32_t get_shellcode_size(void)
{
    return (uint32_t)((uintptr_t)&stager_end - (uintptr_t)&stager);
}

void init_remote_function_pointers(pid_t pid)
{
    if (!attached) {
        if (pt_attach(pid) < 0)
            return;
        attached = true;
    }

    char nid[12] = {0};

    nid_encode("malloc", nid);
    remote_malloc = pt_resolve(pid, nid);
    nid_encode("pthread_create", nid);
    remote_pthread_create = pt_resolve(pid, nid);

    nid_encode("sceKernelDebugOutText", nid);
    sce_functions.sceKernelDebugOutText = (void *)pt_resolve(pid, nid);
    sce_functions.pthread_create_ptr = (void *)remote_pthread_create;
}

int inject_elf(struct proc *proc, void *elf, aniketos_inject_stage *stage_out)
{
    bool ok = true;
    aniketos_inject_stage local_stage;
    aniketos_inject_stage *stage = stage_out ? stage_out : &local_stage;

    *stage = ANIKETOS_INJECT_ATTACH;

    uint64_t original_authid = 0;
    bool restore_authid = false;

    if (proc == NULL || elf == NULL) {
        ok = false;
        goto exit;
    }

    original_authid = set_ucred_to_ptrace();
    restore_authid = original_authid != 0;

    if (!attached) {
        if (pt_attach(proc->pid) < 0) {
            ok = false;
            goto exit;
        }
        attached = true;
    }
    *stage = ANIKETOS_INJECT_LOAD;

    init_remote_function_pointers(proc->pid);
    if (!remote_pthread_create) {
        ok = false;
        goto detach;
    }

    intptr_t elf_entry = elfldr_load(proc->pid, (uint8_t *)elf);
    if (elf_entry <= 0) {
        ok = false;
        goto detach;
    }
    *stage = ANIKETOS_INJECT_BOOTSTRAP;

    intptr_t payload_args = elfldr_payload_args(proc->pid);
    if (payload_args <= 0) {
        ok = false;
        goto detach;
    }

    sce_functions.elf_main = (void *)elf_entry;
    sce_functions.payload_args = (void *)payload_args;

    size_t shellcode_size = get_shellcode_size();
    intptr_t stager_addr = pt_mmap(proc->pid, 0, shellcode_size,
                                   PROT_READ | PROT_WRITE,
                                   MAP_ANONYMOUS | MAP_PRIVATE, -1, 0);
    if (stager_addr == 0 || stager_addr == (intptr_t)-1) {
        ok = false;
        goto detach;
    }

    if (kernel_mprotect(proc->pid, stager_addr, shellcode_size,
                        PROT_READ | PROT_WRITE | PROT_EXEC) != 0) {
        ok = false;
        goto detach;
    }

    if (pt_copyin(proc->pid, (const void *)stager, stager_addr,
                  shellcode_size) != 0) {
        ok = false;
        goto detach;
    }

    intptr_t sce_functions_addr =
        pt_mmap(proc->pid, 0, sizeof(sce_functions), PROT_READ | PROT_WRITE,
                MAP_ANONYMOUS | MAP_PRIVATE, -1, 0);
    if (sce_functions_addr == 0 || sce_functions_addr == (intptr_t)-1) {
        ok = false;
        goto detach;
    }

    if (pt_copyin(proc->pid, &sce_functions, sce_functions_addr,
                  sizeof(sce_functions)) != 0) {
        ok = false;
        goto detach;
    }

    *stage = ANIKETOS_INJECT_THREAD;
    if (pt_call2(proc->pid, stager_addr, (uint64_t)sce_functions_addr,
                 (uint64_t)0, (uint64_t)0, (uint64_t)0, (uint64_t)0,
                 (uint64_t)0) != 0) {
        ok = false;
        goto detach;
    }
    *stage = ANIKETOS_INJECT_DONE;

detach:
    if (pt_detach(proc->pid, 0) == 0)
        attached = false;

exit:
    if (restore_authid)
        (void)kernel_set_ucred_authid(getpid(), original_authid);

    return ok;
}

module_info_t *load_remote_library(pid_t pid, const char *library_path,
                                   const char *library_name)
{
    if (!library_path || !library_name)
        return NULL;

    if (!attached) {
        if (pt_attach(pid) < 0)
            return NULL;
        attached = true;
    }

    if (!remote_malloc)
        return NULL;

    size_t path_size = strlen(library_path) + 1;
    intptr_t library_path_addr =
        pt_call(pid, remote_malloc, (uint64_t)path_size, (uint64_t)0,
                (uint64_t)0, (uint64_t)0, (uint64_t)0, (uint64_t)0);
    if (library_path_addr <= 0)
        return NULL;

    if (mdbg_copyin(pid, library_path, library_path_addr, path_size) != 0)
        return NULL;

    intptr_t load_start_module =
        pt_resolve(pid, nid_sce_kernel_load_start_module);
    if (load_start_module <= 0)
        return NULL;

    if (create_remote_thread(pid, load_start_module, library_path_addr) != 0)
        return NULL;

    if (pt_detach(pid, 0) == 0)
        attached = false;

    module_info_t *module = NULL;
    for (int attempt = 0; attempt <= 100; ++attempt) {
        module = get_module_info(pid, library_name);
        if (module)
            break;
        usleep(500);
    }

    if (pt_attach(pid) == 0)
        attached = true;
    else
        attached = false;

    return module;
}

int create_remote_thread(pid_t pid, uintptr_t target_address,
                         uintptr_t parameters)
{
    if (!attached) {
        if (pt_attach(pid) < 0)
            return -1;
        attached = true;
    }

    if (!remote_malloc || !remote_pthread_create)
        return -1;

    intptr_t thread_ptr =
        pt_call(pid, remote_malloc, (uint64_t)sizeof(pthread_t), (uint64_t)0,
                (uint64_t)0, (uint64_t)0, (uint64_t)0, (uint64_t)0);
    if (thread_ptr <= 0)
        return -1;

    return (int)pt_call(pid, remote_pthread_create, (uint64_t)thread_ptr,
                        (uint64_t)0, (uint64_t)target_address,
                        (uint64_t)parameters, (uint64_t)0, (uint64_t)0);
}
