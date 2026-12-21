/* Copyright (C) 2025 OnionHEN / LightningMods

This program is free software; you can redistribute it and/or modify it
under the terms of the GNU General Public License as published by the
Free Software Foundation; either version 3, or (at your option) any
later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program; see the file COPYING. If not, see
<http://www.gnu.org/licenses/>.  */

#include "faulthandler.h"

#include <aniketos/fault_frame.h>
#include <ps5/klog.h>

#include <setjmp.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>

bool is_handler_enabled = true;

static void (*g_cleanup_handler)(void) = NULL;

static void __attribute__((used)) cleanup_and_jump(void) {
  if (g_cleanup_handler != NULL) {
    g_cleanup_handler();
    g_cleanup_handler = NULL;
  }
  longjmp(g_catch_buf, 1);
}

static uintptr_t __attribute__((naked, noinline)) cleanup_jump_address(void) {
  __asm__ volatile(
      "lea cleanup_and_jump(%rip), %rax\n"
      "ret\n");
}

static void fault_handler(int sig) {
  if (!is_handler_enabled)
    return;
  klog_printf("signal %d received\n", sig);
  aniketos_frame_t *frame = aniketos_current_frame();
  if (frame != NULL)
    frame->addr = cleanup_jump_address();
}

void fault_handler_init(void (*cleanup_handler)(void)) {
  g_cleanup_handler = cleanup_handler;
  signal(SIGSEGV, fault_handler);
  signal(SIGILL, fault_handler);
  signal(SIGBUS, fault_handler);
}
