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
#include "bootstrap_notify.h"

#include <aniketos/fault_frame.h>
#include <signal.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>

static void (*g_cleanup_handler)(void);

void cleanup_and_throw(void) {
	if (g_cleanup_handler != NULL) {
		g_cleanup_handler();
		g_cleanup_handler = NULL;
	}
	bootstrap_notify("notify.crash.resolved");
	exit(0);
}

static uintptr_t __attribute__((naked, noinline)) get_cleanup_function(void) {
	__asm__ volatile(
		"lea cleanup_and_throw(%rip), %rax\n"
		"ret\n"
	);
}

static void fault_handler(int sig) {
	if (sig == SIGSEGV || sig == SIGILL) {
		aniketos_frame_t *frame = aniketos_current_frame();
		if (frame != NULL) {
			frame->addr = get_cleanup_function();
		}
	}
}

void fault_handler_init(void (*cleanup_handler)(void)) {
	g_cleanup_handler = cleanup_handler;
	signal(SIGSEGV, fault_handler);
	signal(SIGILL, fault_handler);
}
