#include "kernel.hpp"
#include "util.hpp"

extern "C" {
	#include <ps5/kernel.h>
}

namespace {

constexpr size_t STRING_BUFFER_SIZE = 0x10;

constexpr size_t SOCKET_PCB_OFFSET = 0x18;
constexpr size_t PCB_INP6_OUTPUT_OPTS_OFFSET = 0x120;
constexpr size_t INP6_OUTPUT_OPTS_LINK_OFFSET = 0x10;
constexpr size_t INP6_OUTPUT_OPTS_FLAGS_OFFSET = 0xc0;

constexpr uint32_t SOCKET_STATE = 0x100;
constexpr uint32_t INP6_OUTPUT_OPTS_FLAGS = 0x13370000;

uintptr_t getInp6OutputOpts(const FdTbl &fdTable, int fd) noexcept {
	const uintptr_t sock = fdTable.getFileData(fd);
	if (sock == 0) [[unlikely]] {
		return 0;
	}
	kwrite<uint32_t>(sock, SOCKET_STATE);
	const uintptr_t pcb = kread<uintptr_t>(sock + SOCKET_PCB_OFFSET);
	if (pcb == 0) [[unlikely]] {
		return 0;
	}
	const uintptr_t outputOpts = kread<uintptr_t>(pcb + PCB_INP6_OUTPUT_OPTS_OFFSET);
	if (outputOpts == 0) [[unlikely]] {
		return 0;
	}
	return outputOpts;
}

}

String getKernelString(uintptr_t addr) {
	String res;
	char buf[STRING_BUFFER_SIZE]{};
	while (true) {
		kernel_copyout(addr + res.length(), buf, sizeof(buf));
		const size_t read = strnlen(buf, sizeof(buf));
		res += StringView{buf, read};
		if (read < sizeof(buf)) {
			return res;
		}
	}
}

UniquePtr<KProc> getProc(int pid) {
	for (auto proc : getAllProcs()) {
		if (proc->pid() == pid) {
			return proc.release();
		}
	}
	return nullptr;
}

bool createReadWriteSockets(const UniquePtr<KProc> &proc, const int *sockets) noexcept {
	const FdTbl fdTable = proc->getFdTbl();
	const uintptr_t masterOutputOpts = getInp6OutputOpts(fdTable, sockets[0]);
	if (masterOutputOpts == 0) [[unlikely]] {
		return false;
	}
	const uintptr_t victimOutputOpts = getInp6OutputOpts(fdTable, sockets[1]);
	if (victimOutputOpts == 0) [[unlikely]] {
		return false;
	}
	kwrite(masterOutputOpts + INP6_OUTPUT_OPTS_LINK_OFFSET,
		victimOutputOpts + INP6_OUTPUT_OPTS_LINK_OFFSET);
	kwrite<uint32_t>(masterOutputOpts + INP6_OUTPUT_OPTS_FLAGS_OFFSET, INP6_OUTPUT_OPTS_FLAGS);
	return true;
}
