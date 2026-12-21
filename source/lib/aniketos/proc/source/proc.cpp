extern "C" {
#include <aniketos/proc.h>
}

namespace {

template <typename Predicate>
struct proc* find_proc(Predicate matches)
{
    intptr_t address = 0;
    if (kernel_copyout(KERNEL_ADDRESS_ALLPROC, &address, sizeof(address)) != 0 || address == 0)
        return NULL;

    struct proc* candidate = static_cast<struct proc*>(malloc(sizeof(struct proc)));
    if (!candidate)
        return NULL;

    while (address != 0)
    {
        if (kernel_copyout(address, candidate, sizeof(struct proc)) != 0)
            break;

        if (matches(*candidate))
            return candidate;

        address = reinterpret_cast<intptr_t>(candidate->p_forw);
    }

    free(candidate);
    return NULL;
}

}

struct proc* find_proc_by_name(const char* proc_name)
{
    if (!proc_name)
        return NULL;

    return find_proc([proc_name](const struct proc& process) {
        return strcmp(process.p_comm, proc_name) == 0;
    });
}

struct proc* get_proc_by_title_id(const char* title_id)
{
    if (!title_id)
        return NULL;

    return find_proc([title_id](const struct proc& process) {
        return strcmp(process.title_id, title_id) == 0;
    });
}

void list_all_proc_and_pid()
{
}

struct proc* get_proc_by_pid(pid_t pid)
{
    return find_proc([pid](const struct proc& process) {
        return process.pid == pid;
    });
}

void list_proc_modules(struct proc*)
{
}

module_info_t* get_module_info(pid_t pid, const char* module_name)
{
    if (!module_name)
        return NULL;

    size_t handle_count = 0;
    if (syscall(SYS_dl_get_list, pid, NULL, 0, &handle_count) < 0 || handle_count == 0)
        return NULL;

    uintptr_t* handles = static_cast<uintptr_t*>(calloc(handle_count, sizeof(uintptr_t)));
    if (!handles)
        return NULL;

    if (syscall(SYS_dl_get_list, pid, handles, handle_count, &handle_count) < 0)
    {
        free(handles);
        return NULL;
    }

    module_info_t* module_info = static_cast<module_info_t*>(malloc(sizeof(module_info_t)));
    if (!module_info)
    {
        free(handles);
        return NULL;
    }

    for (size_t i = 0; i < handle_count; ++i)
    {
        bzero(module_info, sizeof(module_info_t));
        if (syscall(SYS_dl_get_info_2, pid, 1, handles[i], module_info) < 0)
            continue;

        if (!strcmp(module_info->filename, module_name))
        {
            free(handles);
            return module_info;
        }
    }

    free(handles);
    free(module_info);
    return NULL;
}

int get_module_handle(pid_t pid, const char* module_name)
{
    module_info_t* module_info = get_module_info(pid, module_name);
    if (!module_info)
        return 0;

    const int handle = static_cast<int>(module_info->handle);
    free(module_info);
    return handle;
}

