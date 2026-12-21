#include "dbg/args.hpp"
#include "dbg/dbg.hpp"
#include "hijacker/hijacker.hpp"
#include "kernel/kernel.hpp"
#include "nid.hpp"
#include "offsets.hpp"
#include "util.hpp"

extern "C" {
#include <ps5/kernel.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <unistd.h>

int mdbg_call(void *, void *, void *);
}

static constexpr uintptr_t SYSCALL_OFFSET = 10;
static constexpr int DYNLIB_LOAD_PRX_SYSCALL = 0x252;
static constexpr int DYNLIB_DLSYM_SYSCALL = 0x24f;
static constexpr uintptr_t PID_OFFSET = 0xBC;
static constexpr uintptr_t UCRED_OFFSET = 0x40;
static constexpr uintptr_t AUTHID_OFFSET = 0x58;

static uintptr_t getCurrentProc() {
	const pid_t pid = getpid();
	const size_t allproc = offsets::allproc();
	if (allproc == static_cast<size_t>(-1)) {
		return 0;
	}
	uintptr_t proc = kread<uintptr_t>(kernel_base + allproc);
	while (proc != 0) {
		const int cid = kread<int>(proc + PID_OFFSET);
		if (cid == pid) {
			return proc;
		}
		proc = kread<uintptr_t>(proc);
	}
	return 0;
}

namespace dbg {

int __attribute__((noinline)) mdbg_call(DbgArg1 &arg1, DbgArg2 &arg2, DbgArg3 &arg3) {
	AuthidSwapper swapper{DEBUGGER_AUTHID};
	return ::mdbg_call(&arg1, &arg2, &arg3);
}

IdArray getAllPids() {
	static constexpr size_t LENGTH = 10000;
	DbgArg1 arg1{1, DbgCommand::PROCESS_LIST_CMD};
	UniquePtr<int[]> buf{new int[LENGTH]};
	DbgGetPidsArg arg2{buf.get(), LENGTH};
	DbgArg3 arg3{};
	mdbg_call(arg1, arg2, arg3);
	const size_t count = arg3.length < LENGTH ? static_cast<size_t>(arg3.length) : LENGTH;
	return {buf.get(), count};
}

IdArray getAllTids(int pid) {
	static constexpr size_t LENGTH = 0x2000;
	DbgArg1 arg1{1, DbgCommand::THREAD_LIST_CMD};
	UniquePtr<int[]> buf{new int[LENGTH]};
	DbgGetTidsArg arg2{pid, buf.get(), LENGTH};
	DbgArg3 arg3{};
	mdbg_call(arg1, arg2, arg3);
	const size_t count = arg3.length < LENGTH ? static_cast<size_t>(arg3.length) : LENGTH;
	return {buf.get(), count};
}

void ProcessInfo::fillInfo() {
	DbgArg1 arg1{1, DbgCommand::PROCESS_INFO_CMD};
	DbgGetProcInfoArg arg2{_pid, buf.get(), BUF_LENGTH};
	DbgArg3 arg3{};
	mdbg_call(arg1, arg2, arg3);
}

void ThreadInfo::fillInfo() {
	DbgArg1 arg1{1, DbgCommand::THREAD_INFO_CMD};
	DbgGetThreadInfoArg arg2{_pid, _tid, buf.get(), BUF_LENGTH};
	DbgArg3 arg3{};
	mdbg_call(arg1, arg2, arg3);
}

static void kickProcess(int pid) {
	DbgArg1 arg1{1, DbgCommand::ARG2_CMD};
	DbgKickProcessArg arg2{pid};
	DbgArg3 arg3{};
	mdbg_call(arg1, arg2, arg3);
}

void suspend(int pid) {
	kickProcess(pid);
}

void resume(int pid) {
	kickProcess(pid);
}

bool read(int pid, uintptr_t src, void *dst, size_t length) {
	DbgArg1 arg1{1, DbgCommand::READ_CMD};
	DbgReadArg arg2{pid, src, dst, length};
	DbgArg3 arg3{};
	mdbg_call(arg1, arg2, arg3);
	return arg3.length == length;
}

bool write(int pid, uintptr_t dst, const void *src, size_t length) {
	DbgArg1 arg1{1, DbgCommand::WRITE_CMD};
	DbgReadArg arg2{pid, dst, const_cast<void *>(src), length};
	DbgArg3 arg3{};
	mdbg_call(arg1, arg2, arg3);
	return arg3.length == length;
}

uint64_t setAuthId(uint64_t authid) {
	const uintptr_t proc = getCurrentProc();
	if (proc == 0) {
		return 0;
	}
	const uintptr_t ucred = kread<uintptr_t>(proc + UCRED_OFFSET);
	if (ucred == 0) {
		return 0;
	}
	const uint64_t previous = kread<uint64_t>(ucred + AUTHID_OFFSET);
	kwrite(ucred + AUTHID_OFFSET, authid);
	return previous;
}

uintptr_t Tracer::call(const Registers &backup, Registers &jmp) const noexcept {
	if (libkernel_base == 0) [[unlikely]] {
		auto hijacker = Hijacker::getHijacker(pid);
		if (hijacker == nullptr) [[unlikely]] {
			return -1;
		}
		libkernel_base = hijacker->getLibKernelBase();
		if (libkernel_base == 0) [[unlikely]] {
			return -1;
		}
	}

	jmp.rsp(jmp.rsp() - sizeof(uintptr_t));

	if (!dbg::write(pid, jmp.rsp(), &libkernel_base, sizeof(libkernel_base))) {
		return -1;
	}

	if (!setRegisters(jmp)) {
		return -1;
	}

	if (run() < 0) {
		setRegisters(backup);
		return -1;
	}

	if (!getRegisters(jmp)) {
		setRegisters(backup);
		return -1;
	}

	if (!setRegisters(backup)) {
		return -1;
	}

	return jmp.rax();
}

uintptr_t Tracer::syscall(const Registers &backup, Registers &jmp) const noexcept {
	if (syscall_addr == 0) [[unlikely]] {
		auto hijacker = Hijacker::getHijacker(pid);
		if (hijacker == nullptr) [[unlikely]] {
			return -1;
		}
		const uintptr_t address = hijacker->getLibKernelFunctionAddress(nid::get_authinfo);
		if (address == 0) [[unlikely]] {
			return -1;
		}
		syscall_addr = address + SYSCALL_OFFSET;
	}

	jmp.rip(syscall_addr);

	if (!setRegisters(jmp)) {
		return -1;
	}

	if (step() < 0) {
		setRegisters(backup);
		return -1;
	}

	if (!getRegisters(jmp)) {
		setRegisters(backup);
		return -1;
	}

	if (!setRegisters(backup)) {
		return -1;
	}

	return jmp.rax();
}

int Tracer::pipe(int *fildes) const noexcept {
	fildes[0] = -1;
	fildes[1] = -1;
	Registers backup;
	if (!getRegisters(backup)) {
		return -1;
	}
	Registers jmp = backup;
	const uintptr_t rsp = jmp.rsp() - sizeof(uintptr_t[2]);
	if (!dbg::write(pid, rsp, fildes, sizeof(int[2]))) {
		return -1;
	}
	jmp.rax(PIPE2);
	jmp.rsp(rsp);
	jmp.rdi(rsp);
	jmp.rsi(0);
	const int err = static_cast<int>(syscall(backup, jmp));
	if (err != 0) {
		return err;
	}
	if (!dbg::read(pid, rsp, fildes, sizeof(int[2]))) {
		return -1;
	}
	return 0;
}

int Tracer::setsockopt(int s, int level, int optname, const void *optval, unsigned int optlen) const noexcept {
	Registers backup;
	if (!getRegisters(backup)) {
		return -1;
	}
	Registers jmp = backup;
	const uintptr_t rsp = jmp.rsp() - optlen;
	if (!dbg::write(pid, rsp, optval, optlen)) {
		return -1;
	}
	jmp.rax(SETSOCKOPT);
	jmp.rsp(rsp);
	jmp.rdi(s);
	jmp.rsi(level);
	jmp.rdx(optname);
	jmp.r10(rsp);
	jmp.r8(optlen);
	const int err = static_cast<int>(syscall(backup, jmp));
	if (err != 0) {
		return err;
	}
	return 0;
}

int Tracer::dynlib_load_prx(const char *path, int *handle) const noexcept {
	Registers backup;
	if (!getRegisters(backup)) {
		return -1;
	}
	Registers jmp = backup;
	const size_t pathLength = strlen(path) + 1;
	const uintptr_t pathSlot = jmp.rsp() - pathLength;
	const uintptr_t handleSlot = pathSlot - sizeof(int);
	if (!dbg::write(pid, pathSlot, path, pathLength)) {
		return -1;
	}
	jmp.rax(DYNLIB_LOAD_PRX_SYSCALL);
	jmp.rsp(handleSlot);
	jmp.rdi(pathSlot);
	jmp.rsi(0);
	jmp.rdx(handleSlot);
	const int err = static_cast<int>(syscall(backup, jmp));
	if (err != 0) {
		return err;
	}
	if (!dbg::read(pid, handleSlot, handle, sizeof(int))) {
		return -1;
	}
	return 0;
}

int Tracer::dynlib_dlsym(int handle, const char *name, void **address) const noexcept {
	Registers backup;
	if (!getRegisters(backup)) {
		return -1;
	}
	Registers jmp = backup;
	const uintptr_t addressSlot = jmp.rsp() - sizeof(void *);
	const size_t nameLength = strlen(name) + 1;
	const uintptr_t nameSlot = addressSlot - nameLength;
	if (!dbg::write(pid, nameSlot, name, nameLength)) {
		return -1;
	}
	jmp.rax(DYNLIB_DLSYM_SYSCALL);
	jmp.rsp(nameSlot);
	jmp.rdi(handle);
	jmp.rsi(nameSlot);
	jmp.rdx(addressSlot);
	const int err = static_cast<int>(syscall(backup, jmp));
	if (err != 0) {
		return err;
	}
	if (!dbg::read(pid, addressSlot, address, sizeof(void *))) {
		return -1;
	}
	return 0;
}

}
