#pragma once

#include "kernel/kernel.hpp"
#include "rtld.hpp"
#include "kthread.hpp"
#include "../offsets.hpp"
#include "util.hpp"
#include <cstdint>

extern "C" {
	#include <ps5/kernel.h>
	extern int getpid();
	extern uint64_t kernel_base;
}

namespace {

constexpr size_t SELFINFO_SIZE = 0x400;
constexpr size_t SELFINFO_NAME_SIZE = 32;
constexpr size_t SELFINFO_PATH_SIZE = 972;

constexpr size_t FILEDESCENT_SIZE = 0x30;
constexpr size_t PROC_SIZE = 0xc90;
constexpr size_t THREAD_PLIST_OFFSET = 0x10;

}

template <>
inline KIterable<KThread> &KIterable<KThread>::operator++() {
	#ifdef DEBUG
	if (addr == 0) [[unlikely]] {
		return *this;
	}
	#endif
	addr = kread<uintptr_t>(addr + THREAD_PLIST_OFFSET);
	return *this;
}

struct SelfInfo {
	uint32_t type;
	uint32_t ps4_sdk_version;
	uint32_t ps5_sdk_version;
	uint32_t beef_face;
	uint32_t dbbcc;
	char name[SELFINFO_NAME_SIZE];
	char path[SELFINFO_PATH_SIZE];
};

static_assert(sizeof(SelfInfo) == SELFINFO_SIZE, "sizeof(SelfInfo) != 0x400");

class Filedescent : public KernelObject<Filedescent, FILEDESCENT_SIZE> {

	static constexpr size_t FILE_OFFSET = 0;
	static constexpr size_t FLAGS_OFFSET = 0x28;
	static constexpr size_t SEQ_OFFSET = 0x2c;

	public:
		Filedescent(uintptr_t addr) : KernelObject(addr) {}

		uintptr_t file() const {
			return get<uintptr_t, FILE_OFFSET>();
		}

		uint8_t flags() const {
			return get<uint8_t, FLAGS_OFFSET>();
		}

		uint32_t seq() const {
			return get<uint32_t, SEQ_OFFSET>();
		}
};

class FdTbl {
	uintptr_t addr;
	size_t ntables;

	size_t checkIndex(size_t i) const {
		#ifdef DEBUG
		if (i >= ntables) [[unlikely]] {
			fatalf("index %llu is out of bounds for length %llu\n", i, ntables);
		}
		#endif
		return i;
	}

	uintptr_t entryAddress(size_t i) const {
		return addr + (checkIndex(i) * Filedescent::length) + sizeof(ntables);
	}

	public:
		FdTbl(uintptr_t addr) : addr(addr), ntables(static_cast<uint32_t>(kread<uintptr_t>(addr))) {}

		Filedescent operator[](size_t i) const {
			return {entryAddress(i)};
		}

		uintptr_t getFile(size_t i) const {
			return kread<uintptr_t>(entryAddress(i));
		}

		void setFile(size_t i, uintptr_t file) const {
			kwrite(entryAddress(i), file);
		}

		uintptr_t getFileData(size_t i) const {
			return kread<uintptr_t>(getFile(i));
		}

		void setFileData(size_t i, uintptr_t data) const {
			kwrite(getFile(i), data);
		}

		size_t length() const {
			return ntables;
		}
};

class KProc : public KernelObject<KProc, PROC_SIZE> {

	static constexpr size_t UCRED_OFFSET = 0x40;
	static constexpr size_t PATH_OFFSET = 0x3d8;
	static constexpr size_t SHARED_OBJECT_OFFSET = 0x3e8;
	static constexpr size_t PID_OFFSET = 0xbc;
	static constexpr size_t THREADS_OFFSET = 0x10;
	static constexpr size_t FD_OFFSET = 0x48;
	static constexpr size_t TITLEID_OFFSET = 0x470;
	static constexpr size_t TITLE_ID_SIZE = 9;
	static constexpr size_t SELFINFO_OFFSET = 0x588;
	static constexpr size_t SELFINFO_NAME_OFFSET = 0x59c;

	public:
		KProc(uintptr_t addr) : KernelObject(addr) {}

		uintptr_t p_ucred() const {
			return get<uintptr_t, UCRED_OFFSET>();
		}

		UniquePtr<KUcred> ucred() const {
			return new KUcred{p_ucred()};
		}

		int p_pid() const {
			return get<int, PID_OFFSET>();
		}

		int pid() const {
			return p_pid();
		}

		UniquePtr<SharedObject> getSharedObject() const {
			const uintptr_t object = get<uintptr_t, SHARED_OBJECT_OFFSET>();
			if (object == 0) {
				return nullptr;
			}
			return new SharedObject{object, pid()};
		}

		String getPath() const {
			return getString<PATH_OFFSET>();
		}

		KIterator<KThread> p_threads() const {
			return kread<uintptr_t>(address() + THREADS_OFFSET);
		}

		KIterator<KThread> getThreads() const {
			return p_threads();
		}

		UniquePtr<KThread> getThread(int tid) const {
			for (auto thread : getThreads()) {
				if (thread->tid() == tid) {
					return thread.release();
				}
			}
			return nullptr;
		}

		uintptr_t p_fd() const {
			return get<uintptr_t, FD_OFFSET>();
		}

		FdTbl getFdTbl() const {
			return {kread<uintptr_t>(p_fd())};
		}

		const SelfInfo *getSelfInfo() const {
			return reinterpret_cast<const SelfInfo *>(buf + SELFINFO_OFFSET);
		}

		void setName(const StringView &name, bool reload = false) {
			const size_t length = name.length() < (SELFINFO_NAME_SIZE - 1) ? name.length() : (SELFINFO_NAME_SIZE - 1);
			kwrite(address() + SELFINFO_NAME_OFFSET, name.c_str(), length);
			kwrite(address() + SELFINFO_NAME_OFFSET + length, uint8_t{0});
			if (reload) {
				this->reload();
			}
		}

		void setTID(const StringView &tid) {
			const size_t length = tid.length() < TITLE_ID_SIZE ? tid.length() : TITLE_ID_SIZE;
			kwrite(address() + TITLEID_OFFSET, tid.c_str(), length);
			kwrite(address() + TITLEID_OFFSET + length, uint8_t{0});
		}

		String getTitleId() const noexcept {
			return StringView{reinterpret_cast<const char *>(buf) + TITLEID_OFFSET, TITLE_ID_SIZE};
		}

		String titleId() const {
			return getKernelString(address() + TITLEID_OFFSET);
		}
};

inline KIterator<KProc> getAllProcs() {
	const size_t allproc = offsets::allproc();
	return {allproc == static_cast<size_t>(-1) ? 0 : kread<uintptr_t>(kernel_base + allproc)};
}

UniquePtr<KProc> getProc(int pid);

inline UniquePtr<KProc> getProc() {
	return getProc(getpid());
}
