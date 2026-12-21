#pragma once

#include "util.hpp"
#include <string.h>

extern "C" {
	#include <ps5/kernel.h>
}

namespace {

constexpr size_t UCRED_SIZE = 0x168;

}

template <typename T>
void kread(uintptr_t addr, T *dst) {
	kernel_copyout(addr, dst, sizeof(T));
}

template <typename T>
T kread(uintptr_t addr) {
	T dst{};
	kernel_copyout(addr, &dst, sizeof(T));
	return dst;
}

template <unsigned long length>
void kread(uintptr_t addr, uint8_t (&buf)[length]) {
	kernel_copyout(addr, buf, length);
}

template <typename T>
void kwrite(uintptr_t addr, const T &value) {
	kernel_copyin(&value, addr, sizeof(T));
}

template <unsigned long length>
void kwrite(uintptr_t addr, const uint8_t (&buf)[length]) {
	kernel_copyin(buf, addr, length);
}

inline void kwrite(uintptr_t addr, const void *src, size_t length) {
	kernel_copyin(src, addr, length);
}

template <typename ObjBase, unsigned long size>
class KernelObject;

template <class T>
concept SizedKernelObject = requires { T::length; };

template <class T>
concept DerivedKernelObject = requires(T t) {
	static_cast<KernelObject<T, T::length>>(t);
};

template <class T>
concept KernelObjectBase = SizedKernelObject<T> && DerivedKernelObject<T>;

template <KernelObjectBase T>
class KIterable;

String getKernelString(uintptr_t addr);

template <typename ObjBase, unsigned long size>
class KernelObject {

	uintptr_t addr;

	protected:
		template <KernelObjectBase Base>
		friend class KIterable;

		uint8_t buf[__restrict size];

		explicit KernelObject() = default;

		KernelObject(uintptr_t addr) : addr(addr) {
			#ifdef DEBUG
			if (addr == 0) [[unlikely]] {
				fatalf("kernel nullpointer dereference attempted\n");
				volatile void **tmp = nullptr;
				*tmp = nullptr;
			}
			#endif
			kernel_copyout(addr, buf, size);
		}

		void reload() {
			kernel_copyout(addr, buf, size);
		}

		template <typename T, const unsigned long offset>
		T get() const {
			static_assert(offset + sizeof(T) <= size, "field exceeds object size");
			T value;
			memcpy(&value, buf + offset, sizeof(T));
			return value;
		}

		template <const unsigned long offset, typename T>
		void set(T value) {
			static_assert(offset + sizeof(T) <= size, "field exceeds object size");
			memcpy(buf + offset, &value, sizeof(T));
		}

		template <const unsigned long offset>
		String getString() const {
			return getKernelString(get<uintptr_t, offset>());
		}

	public:
		static constexpr size_t length = size;

		KernelObject(KernelObject &&rhs) noexcept = default;
		KernelObject &operator=(KernelObject &&rhs) noexcept = default;
		KernelObject(const KernelObject &rhs) = default;
		KernelObject &operator=(const KernelObject &rhs) = default;
		~KernelObject() noexcept = default;

		explicit operator bool() const {
			return addr != 0;
		}

		const void *data() const {
			return buf;
		}

		uintptr_t address() const {
			return addr;
		}

		void flush() const {
			#ifdef DEBUG
			if (addr == 0) [[unlikely]] {
				fatalf("nullptr dereference\n");
			}
			#endif
			kernel_copyin(buf, addr, size);
		}
};

template <KernelObjectBase T>
struct KIterator;

template <KernelObjectBase T>
class KIterable {

	friend struct KIterator<T>;

	protected:
		uintptr_t addr;

		KIterable(decltype(nullptr)) : addr(0) {}

	public:
		KIterable(uintptr_t addr) : addr(addr) {}

		UniquePtr<T> operator*() {
			return {new T{addr}};
		}

		bool operator!=(const KIterable<T> &rhs) const {
			return addr != rhs.addr;
		}

		KIterable<T> &operator++() {
			#ifdef DEBUG
			if (addr == 0) [[unlikely]] {
				return *this;
			}
			#endif
			uintptr_t next = 0;
			kernel_copyout(addr, &next, sizeof(next));
			addr = next;
			return *this;
		}

		explicit operator bool() const {
			return addr != 0;
		}
};

template <KernelObjectBase T>
struct KIterator {

	uintptr_t addr;

	KIterator(uintptr_t addr) : addr(addr) {}

	KIterable<T> begin() const {
		return {addr};
	}

	KIterable<T> end() const {
		return nullptr;
	}
};

class KUcred : public KernelObject<KUcred, UCRED_SIZE> {

	static constexpr size_t AUTHID_OFFSET = 0x58;

	public:
		KUcred(uintptr_t addr) : KernelObject(addr) {}

		uint64_t authid() const {
			return get<uint64_t, AUTHID_OFFSET>();
		}

		void authid(uint64_t value) {
			set<AUTHID_OFFSET>(value);
		}
};
