#include <stddef.h>
#define _MMAP_DECLARED
#include "dbg/dbg.hpp"
#include "elfldr.hpp"
#include "kernel/proc.hpp"
#include "kernel/rtld.hpp"
#include "sysmodules.hpp"
#include "util.hpp"
#include <netinet/in.h>
#include <ps5/kernel.h>
#include <sys/elf_common.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <unistd.h>

extern "C" {
	#include <sys/_stdint.h>
	#include <stdint.h>
	#include <sys/elf64.h>
	#include <ps5/payload.h>

	int usleep(unsigned int useconds);
	uintptr_t mmap(uintptr_t, size_t, int, int, int, off_t);
	int munmap(uintptr_t addr, uint64_t len);
	int sceKernelJitCreateSharedMemory(int flags, size_t size, int protection, int *p_fd);
	int sceSysmoduleLoadModuleInternal(uint32_t);
	int sceSysmoduleLoadModuleByNameInternal(const char *fname, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
	extern const int _master_sock;
	extern const int _victim_sock;
	extern const int _rw_pipe[2];
	extern const uint64_t _pipe_addr;
}

#include "nid_resolver/resolver.h"

#ifndef IPV6_2292PKTOPTIONS
#define IPV6_2292PKTOPTIONS 25
#endif

namespace {

constexpr size_t NUM_PRELOADED_MODULES = 3;
constexpr int LIBKERNEL_HANDLE = 0x2001;
constexpr int LIBC_HANDLE = 2;

constexpr size_t PAGE_SIZE_BYTES = 0x4000;
constexpr size_t PAGE_ALIGN_MASK = PAGE_SIZE_BYTES - 1;
constexpr size_t STACK_ALIGN = 0x10;

constexpr uint32_t MAP_SHARED = 0x1;
constexpr uint32_t MAP_PRIVATE = 0x2;
constexpr uint32_t MAP_FIXED = 0x10;
constexpr uint32_t MAP_ANONYMOUS = 0x1000;
constexpr uintptr_t MAP_FAILED = ~static_cast<uintptr_t>(0);

constexpr int PROT_READ = 1;
constexpr int PROT_WRITE = 2;
constexpr int PROT_EXEC = 4;
constexpr int PROT_GPU_READ = 0x10;
constexpr int PROT_GPU_WRITE = 0x20;

constexpr uintptr_t UNRESOLVED_WEAK_SYMBOL = static_cast<uintptr_t>(-1);

}

Elf::~Elf() noexcept = default;

Elf::Elf(Hijacker *hijacker, uint8_t *data) noexcept :
		Elf64_Ehdr(*reinterpret_cast<const Elf64_Ehdr *>(data)),
		tracer(hijacker->getPid()),
		phdrs(reinterpret_cast<Elf64_Phdr *>(data + e_phoff)),
		strtab(),
		strtabLength(),
		symtab(),
		symtabLength(),
		relatbl(),
		relaLength(),
		plt(),
		pltLength(),
		hijacker(hijacker),
		textOffset(),
		imagebase(),
		data(data),
		resolver(nullptr),
		mappedMemory(nullptr),
		jitFd(-1) {
}

bool loadLibraries(Hijacker &hijacker, dbg::Tracer &tracer, const Array<String> &names, ManagedResolver &resolver) noexcept;

bool Elf::parseDynamicTable() noexcept {
	const Elf64_Dyn *__restrict dynamicTable = nullptr;
	for (size_t i = 0; i < e_phnum; i++) {
		const Elf64_Phdr *__restrict phdr = phdrs + i;
		if (phdr->p_type == PT_DYNAMIC) {
			dynamicTable = reinterpret_cast<const Elf64_Dyn *>(data + phdr->p_offset);
			break;
		}
	}
	if (dynamicTable == nullptr) [[unlikely]] {
		return false;
	}

	List<const Elf64_Dyn *> neededLibs{};
	uint8_t *const image = data + textOffset;

	for (const Elf64_Dyn *dyn = dynamicTable; dyn->d_tag != DT_NULL; dyn++) {
		switch (dyn->d_tag) {
			case DT_NEEDED:
				neededLibs.push_front(dyn);
				break;
			case DT_RELA:
				relatbl = reinterpret_cast<Elf64_Rela *>(image + dyn->d_un.d_ptr);
				break;
			case DT_RELASZ:
				relaLength = dyn->d_un.d_val / sizeof(Elf64_Rela);
				break;
			case DT_JMPREL:
				plt = reinterpret_cast<Elf64_Rela *>(image + dyn->d_un.d_ptr);
				break;
			case DT_PLTRELSZ:
				pltLength = dyn->d_un.d_val / sizeof(Elf64_Rela);
				break;
			case DT_SYMTAB:
				symtab = reinterpret_cast<Elf64_Sym *>(image + dyn->d_un.d_ptr);
				break;
			case DT_STRTAB:
				strtab = reinterpret_cast<const char *>(image + dyn->d_un.d_ptr);
				break;
			case DT_STRSZ:
				strtabLength = dyn->d_un.d_val;
				break;
			case DT_HASH:
				symtabLength = reinterpret_cast<const uint32_t *>(image + dyn->d_un.d_ptr)[1];
				break;
			default:
				break;
		}
	}

	if (strtabLength == 0 && strtab != nullptr) [[unlikely]] {
		return false;
	}
	if (symtab == nullptr || strtab == nullptr) [[unlikely]] {
		return true;
	}

	Array<String> names{neededLibs.length()};
	int preloadedHandles[NUM_PRELOADED_MODULES];
	size_t preloadedCount = 0;
	size_t nameCount = 0;
	for (const Elf64_Dyn *lib : neededLibs) {
		const StringView filename = strtab + lib->d_un.d_val;
		if (!filename.endswith(".so"_sv)) [[unlikely]] {
			return false;
		}
		if (filename.startswith("libkernel"_sv)) {
			if (preloadedCount >= NUM_PRELOADED_MODULES) [[unlikely]] {
				return false;
			}
			preloadedHandles[preloadedCount++] = LIBKERNEL_HANDLE;
			continue;
		}
		if (filename == "libSceLibcInternal.so"_sv || filename == "libc.so"_sv) {
			if (preloadedCount >= NUM_PRELOADED_MODULES) [[unlikely]] {
				return false;
			}
			preloadedHandles[preloadedCount++] = LIBC_HANDLE;
			continue;
		}
		names[nameCount++] = StringView{filename.c_str(), filename.length() - 3};
	}
	names.shrink(nameCount);

	resolver = new ManagedResolver{};
	if (resolver->reserve_library_memory(preloadedCount + names.length()) != 0) [[unlikely]] {
		return false;
	}

	for (size_t i = 0; i < preloadedCount; i++) {
		auto lib = hijacker->getLib(preloadedHandles[i]);
		if (lib == nullptr) [[unlikely]] {
			return false;
		}
		if (resolver->add_library_metadata(lib->imagebase(), lib->getMetaDataAddress()) != 0) {
			return false;
		}
	}

	if (names.length() > 0) {
		if (!loadLibraries(*hijacker, tracer, names, *resolver)) {
			return false;
		}
	}
	return true;
}

static inline size_t pageAlign(size_t length) noexcept {
	return (length + PAGE_ALIGN_MASK) & ~PAGE_ALIGN_MASK;
}

static bool loadLibrariesInplace(Hijacker &hijacker, const Array<String> &names, ManagedResolver &resolver) noexcept {
	for (const String &name : names) {
		const uint32_t id = SYSMODULES[name];
		const int handle = id != 0
				? sceSysmoduleLoadModuleInternal(id)
				: sceSysmoduleLoadModuleByNameInternal(name.c_str(), 0, 0, 0, 0, 0);
		if (handle == -1) [[unlikely]] {
			return false;
		}
	}

	for (const String &name : names) {
		auto lib = hijacker.getLib(name);
		if (lib == nullptr) [[unlikely]] {
			return false;
		}
		if (resolver.add_library_metadata(lib->imagebase(), lib->getMetaDataAddress()) != 0) {
			return false;
		}
	}
	return true;
}

bool loadLibraries(Hijacker &hijacker, dbg::Tracer &tracer, const Array<String> &names, ManagedResolver &resolver) noexcept {
	if (hijacker.getPid() == getpid()) {
		return loadLibrariesInplace(hijacker, names, resolver);
	}

	static constexpr uint32_t INTERNAL_MASK = 0x80000000;

	const size_t libraryCount = names.length();
	String fullTable{};
	UniquePtr<uintptr_t[]> positions{new uintptr_t[libraryCount]};
	{
		size_t tableSize = 0;
		for (const String &path : names) {
			tableSize += path.length() + 1;
		}
		fullTable.reserve(tableSize);
		size_t index = 0;
		for (const String &path : names) {
			const StringView name{path};
			const uint32_t id = SYSMODULES[name];
			if (id != 0) {
				positions[index++] = id;
			} else {
				positions[index++] = fullTable.length();
				fullTable += path;
				fullTable += '\0';
			}
		}
	}
	const uintptr_t stringTableAddress = hijacker.getDataAllocator().allocate(fullTable.length() + 1);
	if (stringTableAddress == 0) [[unlikely]] {
		return false;
	}
	if (!hijacker.write(stringTableAddress, fullTable.c_str(), fullTable.length() + 1)) [[unlikely]] {
		return false;
	}

	UniquePtr<SharedLib> sysmoduleLib;
	static constexpr int MAX_LOAD_ATTEMPTS = 150;
	for (int attempt = 0; attempt < MAX_LOAD_ATTEMPTS && sysmoduleLib == nullptr; attempt++) {
		sysmoduleLib = hijacker.getLib("libSceSysmodule.sprx");
		if (sysmoduleLib != nullptr) {
			break;
		}
		int handle = -1;
		if (tracer.dynlib_load_prx("/system/common/lib/libSceSysmodule.sprx", &handle) == 0 && handle > 0) {
			sysmoduleLib = hijacker.getLib(handle);
		}
		if (sysmoduleLib == nullptr) {
			usleep(100000);
		}
	}
	if (sysmoduleLib == nullptr) [[unlikely]] {
		return false;
	}

	const uintptr_t loadModuleInternal = hijacker.getFunctionAddress(sysmoduleLib.get(), nid::sceSysmoduleLoadModuleInternal);
	if (loadModuleInternal == 0) [[unlikely]] {
		return false;
	}
	const uintptr_t loadModuleByNameInternal = hijacker.getFunctionAddress(sysmoduleLib.get(), nid::sceSysmoduleLoadModuleByNameInternal);
	if (loadModuleByNameInternal == 0) [[unlikely]] {
		return false;
	}

	for (size_t i = 0; i < libraryCount; i++) {
		int handle = -1;
		if (positions[i] & INTERNAL_MASK) {
			handle = tracer.call<int>(loadModuleInternal, static_cast<uint32_t>(positions[i]));
		} else if (names[i] == "libSceMsgDialog"_sv) {
			if (tracer.dynlib_load_prx("/system/common/lib/libSceMsgDialog.native.sprx", &handle) != 0) [[unlikely]] {
				return false;
			}
		} else {
			handle = tracer.call<int>(loadModuleByNameInternal, stringTableAddress + positions[i], 0, 0, 0, 0, 0);
		}

		if (handle == -1) [[unlikely]] {
			return false;
		}
		auto lib = names[i] == "libSceMsgDialog"_sv
				? hijacker.getLib("libSceMsgDialog.native")
				: hijacker.getLib(names[i]);
		if (lib == nullptr) [[unlikely]] {
			return false;
		}
		if (resolver.add_library_metadata(lib->imagebase(), lib->getMetaDataAddress()) != 0) {
			return false;
		}
	}
	return true;
}

static inline bool isLoadable(const Elf64_Phdr *__restrict phdr) {
	return phdr->p_type == PT_LOAD || phdr->p_type == PT_GNU_EH_FRAME;
}

static int createJitSharedMemory(int flags, size_t size, int protection) noexcept {
	int fd = -1;
	if (sceKernelJitCreateSharedMemory(flags, size, protection, &fd) != 0) {
		return -1;
	}
	return fd;
}

static inline int toMmapProt(const Elf64_Phdr *__restrict phdr) noexcept {
	int prot = 0;
	if (phdr->p_flags & PF_X) [[unlikely]] {
		prot |= PROT_EXEC;
	}
	if (phdr->p_flags & PF_R) [[likely]] {
		prot |= PROT_READ | PROT_GPU_READ;
	}
	if (phdr->p_flags & PF_W) {
		prot |= PROT_WRITE | PROT_GPU_WRITE;
	}
	return prot;
}

bool Elf::processProgramHeaders() noexcept {
	size_t textLength = 0;
	size_t totalSize = 0;
	size_t nonExecutableCount = 0;
	const Elf64_Phdr *__restrict text = nullptr;
	for (size_t i = 0; i < e_phnum; i++) {
		const Elf64_Phdr *__restrict phdr = phdrs + i;
		if (!isLoadable(phdr)) {
			continue;
		}
		const size_t segmentEnd = pageAlign(phdr->p_paddr + phdr->p_memsz);
		if (segmentEnd > totalSize) {
			totalSize = segmentEnd;
		}
		if (phdr->p_flags & PF_X) [[unlikely]] {
			text = phdr;
			textLength = pageAlign(phdr->p_memsz);
			textOffset = phdr->p_offset;
		} else {
			nonExecutableCount++;
		}
	}
	if (text == nullptr) {
		return false;
	}

	const bool inplace = hijacker->getPid() == getpid();
	size_t mappedIndex = 0;
	const auto cleanup = [this, inplace, &mappedIndex]() {
		for (size_t i = 0; i < mappedIndex; i++) {
			if (inplace) {
				munmap(mappedMemory[i].mem, mappedMemory[i].len);
			} else {
				tracer.munmap(mappedMemory[i].mem, mappedMemory[i].len);
			}
		}
		mappedIndex = 0;
		mappedMemory = nullptr;
		if (jitFd != -1) {
			if (inplace) {
				close(jitFd);
			} else {
				tracer.close(jitFd);
			}
			jitFd = -1;
		}
	};
	mappedMemory = Array<MappedMemory>{nonExecutableCount + 1};

	const uintptr_t reserved = inplace
			? mmap(0, totalSize, PROT_READ, MAP_ANONYMOUS | MAP_PRIVATE, -1, 0)
			: tracer.mmap(0, totalSize, PROT_READ, MAP_ANONYMOUS | MAP_PRIVATE, -1, 0);
	if (reserved == MAP_FAILED) [[unlikely]] {
		cleanup();
		return false;
	}

	if (inplace) {
		munmap(reserved, totalSize);
	} else {
		tracer.munmap(reserved, totalSize);
	}

	const int fd = inplace
			? createJitSharedMemory(0, textLength, PROT_READ | PROT_WRITE | PROT_EXEC | PROT_GPU_READ)
			: tracer.jitshm_create(0, textLength, PROT_READ | PROT_WRITE | PROT_EXEC | PROT_GPU_READ);
	if (fd < 0) [[unlikely]] {
		cleanup();
		return false;
	}
	jitFd = fd;

	imagebase = inplace
			? mmap(reserved, textLength, toMmapProt(text), MAP_FIXED | MAP_SHARED, fd, 0)
			: tracer.mmap(reserved, textLength, toMmapProt(text), MAP_FIXED | MAP_SHARED, fd, 0);
	if (imagebase == MAP_FAILED) [[unlikely]] {
		cleanup();
		return false;
	}
	mappedMemory[mappedIndex++] = {imagebase, textLength};
	if (imagebase != reserved) {
		cleanup();
		return false;
	}

	for (size_t i = 0; i < e_phnum; i++) {
		const Elf64_Phdr *__restrict phdr = phdrs + i;
		if (!isLoadable(phdr) || (phdr->p_flags & PF_X)) {
			continue;
		}
		const uintptr_t address = phdr->p_paddr + imagebase;
		const size_t size = pageAlign(phdr->p_memsz);
		const int prot = toMmapProt(phdr);
		const uintptr_t result = inplace
				? mmap(address, size, prot, MAP_FIXED | MAP_ANONYMOUS | MAP_PRIVATE, -1, 0)
				: tracer.mmap(address, size, prot, MAP_FIXED | MAP_ANONYMOUS | MAP_PRIVATE, -1, 0);
		if (result == MAP_FAILED) [[unlikely]] {
			cleanup();
			return false;
		}
		if (result != address) {
			cleanup();
			return false;
		}
		mappedMemory[mappedIndex++] = {address, size};
	}
	return true;
}

using DlsymFunction = int(int, const char *, void *);

static int rwPipe[2];
static int rwPair[2];

static struct InternalPayloadArgs {
	struct payload_args args;
	int payloadout;
} gResult;

static uintptr_t setupKernelRWInplace(const Hijacker &hijacker) {
	const uintptr_t dlsym = hijacker.getLibKernelFunctionAddress(nid::sceKernelDlsym);
	if (dlsym == 0) [[unlikely]] {
		return 0;
	}
	rwPipe[0] = _rw_pipe[0];
	rwPipe[1] = _rw_pipe[1];
	rwPair[0] = _master_sock;
	rwPair[1] = _victim_sock;
	gResult.payloadout = 0;
	gResult.args = {
		.sys_dynlib_dlsym = reinterpret_cast<DlsymFunction *>(dlsym),
		.rwpipe = rwPipe,
		.rwpair = rwPair,
		.kpipe_addr = static_cast<intptr_t>(_pipe_addr),
		.kdata_base_addr = static_cast<intptr_t>(kernel_base),
		.payloadout = &gResult.payloadout
	};
	return reinterpret_cast<uintptr_t>(&gResult);
}

uintptr_t Elf::setupKernelRW() noexcept {
	if (hijacker->getPid() == getpid()) {
		return setupKernelRWInplace(*hijacker);
	}

	const uintptr_t dlsym = hijacker->getLibKernelFunctionAddress(nid::sceKernelDlsym);
	if (dlsym == 0) [[unlikely]] {
		return 0;
	}

	int files[4] = {-1, -1, -1, -1};
	files[0] = tracer.socket(AF_INET6, SOCK_DGRAM, IPPROTO_UDP);
	files[1] = tracer.socket(AF_INET6, SOCK_DGRAM, IPPROTO_UDP);
	if (files[0] == -1 || files[1] == -1) [[unlikely]] {
		if (files[0] != -1) {
			tracer.close(files[0]);
		}
		if (files[1] != -1) {
			tracer.close(files[1]);
		}
		return 0;
	}
	if (tracer.pipe(files + 2) != 0) [[unlikely]] {
		tracer.close(files[0]);
		tracer.close(files[1]);
		return 0;
	}

	unsigned int buf[]{20, IPPROTO_IPV6, IPV6_TCLASS, 0, 0, 0};
	if (tracer.setsockopt(files[0], IPPROTO_IPV6, IPV6_2292PKTOPTIONS, buf, sizeof(buf)) != 0) [[unlikely]] {
		for (int fd : files) {
			tracer.close(fd);
		}
		return 0;
	}
	__builtin_memset(buf, 0, sizeof(buf));
	if (tracer.setsockopt(files[1], IPPROTO_IPV6, IPV6_PKTINFO, buf, sizeof(buf) - sizeof(int)) != 0) [[unlikely]] {
		for (int fd : files) {
			tracer.close(fd);
		}
		return 0;
	}

	auto proc = hijacker->getProc();
	if (proc == nullptr) [[unlikely]] {
		for (int fd : files) {
			tracer.close(fd);
		}
		return 0;
	}
	if (!createReadWriteSockets(proc, files)) [[unlikely]] {
		for (int fd : files) {
			tracer.close(fd);
		}
		return 0;
	}

	const auto fdTable = proc->getFdTbl();
	const uintptr_t pipeFile = fdTable.getFile(files[2]);
	if (pipeFile == 0) [[unlikely]] {
		for (int fd : files) {
			tracer.close(fd);
		}
		return 0;
	}
	const uintptr_t pipeAddress = kread<uintptr_t>(pipeFile);

	dbg::Registers regs;
	if (!tracer.getRegisters(regs)) [[unlikely]] {
		for (int fd : files) {
			tracer.close(fd);
		}
		return 0;
	}
	regs.rsp(regs.rsp() - sizeof(files));
	const uintptr_t filesAddress = regs.rsp();
	if (!hijacker->write(filesAddress, files, sizeof(files))) [[unlikely]] {
		for (int fd : files) {
			tracer.close(fd);
		}
		return 0;
	}
	regs.rsp(regs.rsp() - sizeof(int) - sizeof(payload_args));
	const uintptr_t argsAddress = regs.rsp();

	payload_args result = {
		.sys_dynlib_dlsym = reinterpret_cast<DlsymFunction *>(dlsym),
		.rwpipe = reinterpret_cast<int *>(filesAddress) + 2,
		.rwpair = reinterpret_cast<int *>(filesAddress),
		.kpipe_addr = static_cast<intptr_t>(pipeAddress),
		.kdata_base_addr = static_cast<intptr_t>(kernel_base),
		.payloadout = reinterpret_cast<int *>(argsAddress + sizeof(payload_args))
	};
	if (!hijacker->write(argsAddress, &result, sizeof(result))) [[unlikely]] {
		for (int fd : files) {
			tracer.close(fd);
		}
		return 0;
	}
	const int payloadout = 0;
	if (!hijacker->write(argsAddress + sizeof(payload_args), &payloadout, sizeof(payloadout))) [[unlikely]] {
		for (int fd : files) {
			tracer.close(fd);
		}
		return 0;
	}
	if (!tracer.setRegisters(regs)) [[unlikely]] {
		for (int fd : files) {
			tracer.close(fd);
		}
		return 0;
	}
	return argsAddress;
}

bool Elf::load() noexcept {
	static constexpr int MAX_WRITE_ATTEMPTS = 12;
	for (size_t i = 0; i < e_phnum; i++) {
		const Elf64_Phdr *__restrict phdr = phdrs + i;
		if (!isLoadable(phdr) || phdr->p_filesz == 0) {
			continue;
		}
		const uintptr_t address = phdr->p_paddr + imagebase;
		int attempts = 0;
		while (!hijacker->write(address, data + phdr->p_offset, phdr->p_filesz)) {
			if (++attempts >= MAX_WRITE_ATTEMPTS) [[unlikely]] {
				return false;
			}
		}
	}
	return true;
}

bool Elf::launch() noexcept {
	if (!processProgramHeaders()) [[unlikely]] {
		return false;
	}
	const bool inplace = hijacker->getPid() == getpid();
	const auto cleanup = [this, inplace]() {
		if (mappedMemory == nullptr) {
			return;
		}
		for (const auto &memory : mappedMemory) {
			if (inplace) {
				munmap(memory.mem, memory.len);
			} else {
				tracer.munmap(memory.mem, memory.len);
			}
		}
		mappedMemory = nullptr;
		if (jitFd != -1) {
			if (inplace) {
				close(jitFd);
			} else {
				tracer.close(jitFd);
			}
			jitFd = -1;
		}
	};
	if (!parseDynamicTable()) [[unlikely]] {
		cleanup();
		return false;
	}
	if (!processRelocations()) [[unlikely]] {
		cleanup();
		return false;
	}
	if (!processPltRelocations()) [[unlikely]] {
		cleanup();
		return false;
	}
	if (!load()) [[unlikely]] {
		cleanup();
		return false;
	}
	const uintptr_t args = setupKernelRW();
	if (args == 0) [[unlikely]] {
		cleanup();
		return false;
	}
	const bool started = start(args);
	if (!started) [[unlikely]] {
		cleanup();
	}
	return started;
}

static void correctRsp(dbg::Registers &regs) noexcept {
	constexpr uintptr_t STACK_ALIGN_MASK = ~(static_cast<uintptr_t>(STACK_ALIGN) - 1);
	regs.rsp((regs.rsp() & STACK_ALIGN_MASK) - sizeof(uintptr_t));
}

bool Elf::start(uintptr_t args) noexcept {
	if (hijacker->getPid() == getpid()) {
		const auto entry = reinterpret_cast<int (*)(uintptr_t)>(imagebase + e_entry);
		const bool success = entry(args) == 0;
		for (const auto &memory : mappedMemory) {
			munmap(memory.mem, memory.len);
		}
		mappedMemory = nullptr;
		if (jitFd != -1) {
			close(jitFd);
			jitFd = -1;
		}
		return success;
	}

	dbg::Registers regs;
	if (!tracer.getRegisters(regs)) [[unlikely]] {
		return false;
	}
	correctRsp(regs);
	regs.rdi(args);
	regs.rip(imagebase + e_entry);
	return tracer.setRegisters(regs);
}

uintptr_t Elf::getSymbolAddress(const Elf64_Rela *__restrict rel) const noexcept {
	if (symtab == nullptr || strtab == nullptr) [[unlikely]] {
		return 0;
	}
	const size_t symbolIndex = ELF64_R_SYM(rel->r_info);
	if (symtabLength != 0 && symbolIndex >= symtabLength) [[unlikely]] {
		return 0;
	}
	const Elf64_Sym *__restrict sym = symtab + symbolIndex;
	if (sym->st_shndx != SHN_UNDEF) {
		return imagebase + sym->st_value;
	}
	if (ELF64_ST_BIND(sym->st_info) == STB_WEAK) {
		return UNRESOLVED_WEAK_SYMBOL;
	}
	return resolver->lookup_symbol(strtab + sym->st_name);
}

bool Elf::processRelocations() noexcept {
	if (relatbl == nullptr) [[unlikely]] {
		return true;
	}
	uint8_t *const image = data + textOffset;
	const size_t length = relaLength;
	for (size_t i = 0; i < length; i++) {
		const Elf64_Rela *__restrict rel = relatbl + i;
		switch (ELF64_R_TYPE(rel->r_info)) {
			case R_X86_64_64: {
				const uintptr_t symbol = getSymbolAddress(rel);
				if (symbol == 0) [[unlikely]] {
					return false;
				}
				const uintptr_t value = symbol == UNRESOLVED_WEAK_SYMBOL ? 0 : symbol;
				*reinterpret_cast<uintptr_t *>(image + rel->r_offset) = value + rel->r_addend;
				break;
			}
			case R_X86_64_GLOB_DAT: {
				const uintptr_t symbol = getSymbolAddress(rel);
				if (symbol == 0) [[unlikely]] {
					return false;
				}
				const uintptr_t value = symbol == UNRESOLVED_WEAK_SYMBOL ? 0 : symbol;
				*reinterpret_cast<uintptr_t *>(image + rel->r_offset) = value;
				break;
			}
			case R_X86_64_RELATIVE: {
				*reinterpret_cast<uintptr_t *>(image + rel->r_offset) = imagebase + rel->r_addend;
				break;
			}
			case R_X86_64_JMP_SLOT: {
				const uintptr_t symbol = getSymbolAddress(rel);
				if (symbol == 0) [[unlikely]] {
					return false;
				}
				const uintptr_t value = symbol == UNRESOLVED_WEAK_SYMBOL ? 0 : symbol;
				*reinterpret_cast<uintptr_t *>(image + rel->r_offset) = value;
				break;
			}
			default:
				return false;
		}
	}
	return true;
}

bool Elf::processPltRelocations() noexcept {
	if (plt == nullptr) [[unlikely]] {
		return true;
	}
	uint8_t *const image = data + textOffset;
	const size_t length = pltLength;
	for (size_t i = 0; i < length; i++) {
		const Elf64_Rela *__restrict rel = plt + i;
		if (ELF64_R_TYPE(rel->r_info) != R_X86_64_JMP_SLOT) [[unlikely]] {
			return false;
		}
		const uintptr_t symbol = getSymbolAddress(rel);
		if (symbol == 0) {
			return false;
		}
		const uintptr_t value = symbol == UNRESOLVED_WEAK_SYMBOL ? 0 : symbol;
		*reinterpret_cast<uintptr_t *>(image + rel->r_offset) = value;
	}
	return true;
}
