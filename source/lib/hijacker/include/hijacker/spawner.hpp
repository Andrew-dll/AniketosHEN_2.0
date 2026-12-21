#pragma once

#include "dbg.hpp"
#include "hijacker/hijacker.hpp"
#include "nid.hpp"
#include "util.hpp"
#include <stdint.h>
#include <unistd.h>

class Spawner {
	dbg::IdArray pids;
	uintptr_t nanosleepOffset;
	int pid;

	static uintptr_t getNanosleepOffset(const Hijacker &hijacker) {
		const uintptr_t base = hijacker.getLibKernelBase();
		if (base == 0) [[unlikely]] {
			return 0;
		}
		const uintptr_t address = hijacker.getLibKernelFunctionAddress(nid::_nanosleep);
		if (address < base) [[unlikely]] {
			return 0;
		}
		return address - base;
	}

	static uintptr_t getNanosleepOffset() {
		const auto hijacker = Hijacker::getHijacker(getpid());
		if (hijacker == nullptr) [[unlikely]] {
			return 0;
		}
		return getNanosleepOffset(*hijacker);
	}

	public:
		Spawner() : pids(dbg::getAllPids()), nanosleepOffset(getNanosleepOffset()), pid(getpid()) {}
		Spawner(const Hijacker &hijacker) : pids(dbg::getAllPids()), nanosleepOffset(getNanosleepOffset(hijacker)), pid(hijacker.getPid()) {}
		UniquePtr<Hijacker> bootstrap(Hijacker &hijacker);
		UniquePtr<Hijacker> spawn();
};
