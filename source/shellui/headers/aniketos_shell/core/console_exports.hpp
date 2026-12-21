#pragma once

#include <cstdint>
#include <sys/types.h>

extern int (*sceKernelGetHwModelName)(char *name);
extern int (*sceKernelGetHwSerialNumber)(char *serial);
extern long (*sceKernelGetCpuFrequency)(void);
extern int (*sceShellCoreUtilGetFreeSizeOfUserPartition)(uint64_t *free_bytes,
                                                         uint64_t *total_bytes);
extern int (*sceShellCoreUtilGetEffectiveTotalSizeOfUserPartition)(
    uint64_t *total_bytes);

namespace ConsoleExports {

void Resolve(pid_t pid);
void LogResolved();

}
