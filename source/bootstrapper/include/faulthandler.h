#pragma once

#include <setjmp.h>

#if defined __cplusplus
extern "C" {
#endif

extern jmp_buf g_catch_buf;

void fault_handler_init(void (*cleanup_handler)(void));

#if defined __cplusplus
}
#endif
