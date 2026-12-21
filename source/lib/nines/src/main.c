#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>

#include "../include/injector.h"
#include "../include/notify.h"
#include "../include/proc.h"

bool Inject_Toolbox(int pid, uint8_t *elf, aniketos_inject_stage *stage_out)
{
    if (stage_out)
        *stage_out = ANIKETOS_INJECT_ATTACH;

    if (pid <= 0 || !elf) {
        notify_send("Invalid ToolBox arguments");
        return false;
    }

    struct proc *target_proc = get_proc_by_pid(pid);
    if (!target_proc)
        return false;

    bool success = inject_elf(target_proc, elf, stage_out);
    free(target_proc);

    return success;
}
