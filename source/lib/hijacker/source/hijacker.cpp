#include "hijacker.hpp"
#include "kernel/kernel.hpp"
#include "offsets.hpp"
#include "util.hpp"
#include <ps5/kernel.h>
#include <stdint.h>

UniquePtr<Hijacker> Hijacker::getHijacker(const StringView &processName) {
	UniquePtr<SharedObject> object;
	for (dbg::ProcessInfo info : dbg::getProcesses()) {
		if (info.name() == processName) {
			auto proc = ::getProc(info.pid());
			if (proc == nullptr) [[unlikely]] {
				return nullptr;
			}
			object = proc->getSharedObject();
			break;
		}
	}
	if (object == nullptr) {
		return nullptr;
	}
	return new Hijacker{object.release()};
}

int Hijacker::getMainThreadId() const {
	if (mainThreadId == -1) {
		for (dbg::ThreadInfo info : dbg::getThreads(obj->pid)) {
			const StringView name = info.name();
			if (name.contains("Main") || name.contains(".")) {
				mainThreadId = info.tid();
				break;
			}
		}
	}
	return mainThreadId;
}

UniquePtr<TrapFrame> Hijacker::getTrapFrame() const {
	const int tid = getMainThreadId();
	if (tid == -1) [[unlikely]] {
		return nullptr;
	}
	auto proc = ::getProc(getPid());
	if (proc == nullptr) [[unlikely]] {
		return nullptr;
	}
	auto thread = proc->getThread(tid);
	if (thread == nullptr) [[unlikely]] {
		return nullptr;
	}
	return thread->getFrame();
}

void Hijacker::jailbreak(bool escapeSandbox) const {
	auto proc = getProc();
	if (proc == nullptr) [[unlikely]] {
		return;
	}
	const uintptr_t ucred = proc->p_ucred();
	const uintptr_t fd = proc->p_fd();
	if (ucred == 0) [[unlikely]] {
		return;
	}
	const uint32_t uid = kread<uint32_t>(ucred + 0x04);
	if (uid == 0 && !escapeSandbox) {
		return;
	}
	if (escapeSandbox && fd == 0) [[unlikely]] {
		return;
	}

	constexpr uint64_t AUTHID = 0x4801000000000013ULL;
	constexpr int64_t CAPS = -1;
	constexpr uint8_t ATTR = 0x80;

	uintptr_t rootVnode = 0;
	if (escapeSandbox) {
		const size_t rootVnodeOffset = offsets::root_vnode();
		if (rootVnodeOffset == static_cast<size_t>(-1)) [[unlikely]] {
			return;
		}
		rootVnode = kread<uintptr_t>(kernel_base + rootVnodeOffset);
		if (rootVnode == 0) [[unlikely]] {
			return;
		}
	}

	const uint32_t zero = 0;
	kwrite(ucred + 0x04, zero);
	kwrite(ucred + 0x08, zero);
	kwrite(ucred + 0x0C, zero);
	kwrite(ucred + 0x10, zero);
	kwrite(ucred + 0x14, zero);

	if (escapeSandbox) {
		kwrite(fd + 0x10, rootVnode);
		kwrite(fd + 0x18, rootVnode);
	}

	kwrite(ucred + 0x58, AUTHID);
	kwrite(ucred + 0x60, CAPS);
	kwrite(ucred + 0x68, CAPS);
	kwrite(ucred + 0x83, ATTR);
}

uintptr_t Hijacker::getFunctionAddress(const SharedLib *lib, const Nid &fname) const noexcept {
	if (lib == nullptr) [[unlikely]] {
		return 0;
	}
	RtldMeta *meta = lib->getMetaData();
	if (meta == nullptr) [[unlikely]] {
		return 0;
	}
	rtld::ElfSymbol sym = meta->getSymbolTable()[fname];
#ifdef DEBUG
	if (!sym) [[unlikely]] {
		fatalf("failed to get symbol for %s %s\n", lib->getPath().c_str(), fname.str);
	}
#endif
	return sym ? sym.vaddr() : 0;
}
