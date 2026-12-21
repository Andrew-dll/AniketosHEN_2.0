#pragma once

#include "dbg.hpp"
#include "hijacker/allocator.hpp"
#include "kernel.hpp"
#include "memory.hpp"
#include "util.hpp"
#include <sys/_stdint.h>

class Hijacker {

#ifndef LIBKERNEL_HANDLE
	static constexpr int LIBKERNEL_HANDLE = 0x2001;
#endif

	UniquePtr<SharedObject> obj;

	protected:
		friend class Spawner;
		ProcessMemoryAllocator textAllocator;
		ProcessMemoryAllocator dataAllocator;

	private:
		mutable UniquePtr<SharedLib> libkernel;
		mutable int mainThreadId = -1;
		bool isMainThreadRunning = true;

		Hijacker(SharedObject *object) : obj(object), textAllocator(nullptr), dataAllocator(nullptr), libkernel(nullptr) {
			SharedLib *eboot = nullptr;
			while (eboot == nullptr) {
				eboot = obj->getEboot();
			}
			while (textAllocator == nullptr) {
				textAllocator = ProcessMemoryAllocator(eboot->getTextSection());
			}
			while (dataAllocator == nullptr) {
				dataAllocator = ProcessMemoryAllocator(eboot->getDataSection());
			}
		}

		RtldMeta *getLibKernelMetaData() const {
			auto *lib = getLibKernel();
			return lib ? lib->getMetaData() : nullptr;
		}

		int getMainThreadId() const;

	public:
		uintptr_t getLibKernelBase() const {
			RtldMeta *meta = getLibKernelMetaData();
			return meta ? meta->imageBase : 0;
		}

		static UniquePtr<Hijacker> getHijacker(const StringView &processName);
		static UniquePtr<Hijacker> getHijacker(int pid) {
			auto proc = ::getProc(pid);
			if (proc == nullptr) [[unlikely]] {
				return nullptr;
			}

			auto sharedObject = proc->getSharedObject();
			if (sharedObject == nullptr) {
				return nullptr;
			}

			return new Hijacker{sharedObject.release()};
		}

		UniquePtr<KProc> getProc() const {
			return ::getProc(getPid());
		}

		void suspend() {
			if (isMainThreadRunning) {
				dbg::suspend(obj->pid);
				isMainThreadRunning = false;
			}
		}

		void resume() {
			if (!isMainThreadRunning) {
				dbg::resume(obj->pid);
				isMainThreadRunning = true;
			}
		}

		int getPid() const {
			return obj->pid;
		}

		SharedLib *getEboot() const {
			return obj->getEboot();
		}

		uintptr_t imagebase() const {
			auto eboot = obj->getEboot();
			return eboot ? eboot->imagebase() : 0;
		}

		SharedLib *getLibKernel() const {
			if (libkernel == nullptr) [[unlikely]] {
				libkernel = obj->getLib(LIBKERNEL_HANDLE);
			}
			return libkernel.get();
		}

		UniquePtr<SharedLib> getLib(int handle) const {
			return obj->getLib(handle);
		}

		UniquePtr<SharedLib> getLib(const StringView &name) const {
			return obj->getLib(name);
		}

		SharedLibIterator getLibs() const {
			return obj->getLibs();
		}

		UniquePtr<TrapFrame> getTrapFrame() const;
		void jailbreak(bool escapeSandbox = true) const;
		uintptr_t getFunctionAddress(const SharedLib *lib, const Nid &fname) const noexcept;

		uintptr_t getLibKernelFunctionAddress(const Nid &fname) const {
			return getFunctionAddress(getLibKernel(), fname);
		}

		ProcessMemoryAllocator &getDataAllocator() {
			return dataAllocator;
		}

		ProcessMemoryAllocator &getTextAllocator() {
			return textAllocator;
		}

		UniquePtr<uint8_t[]> read(uintptr_t src, size_t size) {
			return dbg::read(getPid(), src, size).release();
		}

		bool read(uintptr_t src, void *dst, size_t size) {
			return dbg::read(getPid(), src, dst, size);
		}

		template <typename T>
		T read(uintptr_t vaddr) {
			T value{};
			read(vaddr, &value, sizeof(value));
			return value;
		}

		template <size_t size>
		bool write(uintptr_t vaddr, const uint8_t(&buf)[size]) {
			return dbg::write(getPid(), vaddr, buf, size);
		}

		bool write(uintptr_t vaddr, const void *src, size_t size) {
			return dbg::write(getPid(), vaddr, src, size);
		}

		template <typename T>
		bool write(uintptr_t vaddr, const T &value) {
			return write(vaddr, &value, sizeof(value));
		}

		template <typename T>
		ProcessPointer<T> getPointer(uintptr_t addr) const {
			return {getPid(), addr};
		}
};
