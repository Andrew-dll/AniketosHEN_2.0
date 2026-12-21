#pragma once

#include "kernel/proc.hpp"
#include "util.hpp"

bool createReadWriteSockets(const UniquePtr<KProc> &proc, const int *sockets) noexcept;

inline bool createReadWriteSockets(int pid, const int *sockets) noexcept {
	auto proc = getProc(pid);
	if (proc == nullptr) {
		return false;
	}
	return createReadWriteSockets(proc, sockets);
}
