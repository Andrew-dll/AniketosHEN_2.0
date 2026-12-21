#pragma once

#include <setjmp.h>

#ifdef __cplusplus
extern "C" {
#endif

extern jmp_buf g_catch_buf;

void fault_handler_init(void (*cleanup_handler)(void));

#ifdef __cplusplus
}
#endif
