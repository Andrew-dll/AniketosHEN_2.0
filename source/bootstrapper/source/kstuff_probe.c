/* Copyright (C) 2025 OnionHEN / LightningMods */

#include "kstuff_probe.h"

#include <stddef.h>

int sceKernelMprotect(void *addr, size_t len, int prot);

bool kstuff_already_running(void) {
	char probe[100] = {0};
	return sceKernelMprotect(probe, sizeof(probe), 0x7) == 0;
}
