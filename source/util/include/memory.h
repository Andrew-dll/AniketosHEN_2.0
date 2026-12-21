#pragma once

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

extern uintptr_t kernel_base;

int32_t kernel_copyin(const void *src, intptr_t kdest, size_t length);
int32_t kernel_copyout(intptr_t ksrc, void *dest, size_t length);

#ifdef __cplusplus
}
#endif
