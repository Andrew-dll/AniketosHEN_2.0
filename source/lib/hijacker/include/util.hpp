#pragma once
#include <string.h>
extern "C" {
	#include <stddef.h>
	#include <stdint.h>
	#include <stdlib.h>
}

#ifdef DEBUG
#ifdef CAN_EXIT
template <typename ...Types>
[[noreturn]] static void fatalf(const char *, Types...) {
	exit(0);
}
#else
template <typename ...Types>
static void fatalf(const char *, Types...) {
}
#endif
#endif

template <typename T>
class UniquePtr {
	T *ptr;

	public:
		UniquePtr() noexcept : ptr(nullptr) {}
		UniquePtr(decltype(nullptr)) noexcept : ptr(nullptr) {}
		UniquePtr(T *ptr) noexcept : ptr(ptr) {}
		UniquePtr(const UniquePtr &rhs) = delete;
		UniquePtr &operator=(const UniquePtr &rhs) = delete;
		UniquePtr(UniquePtr &&rhs) noexcept : ptr(rhs.ptr) {
			rhs.ptr = nullptr;
		}
		UniquePtr &operator=(UniquePtr &&rhs) noexcept {
			if (this != &rhs) {
				delete ptr;
				ptr = rhs.ptr;
				rhs.ptr = nullptr;
			}
			return *this;
		}
		~UniquePtr() { delete ptr; }

		explicit operator bool() const {
			return ptr != nullptr;
		}

		T &operator*() {
			#ifdef DEBUG
			if (ptr == nullptr) [[unlikely]] {
				fatalf("nullptr dereference\n");
			}
			#endif
			return *ptr;
		}

		const T &operator*() const {
			#ifdef DEBUG
			if (ptr == nullptr) [[unlikely]] {
				fatalf("nullptr dereference\n");
			}
			#endif
			return *ptr;
		}

		T *operator->() const {
			#ifdef DEBUG
			if (ptr == nullptr) [[unlikely]] {
				fatalf("nullptr dereference\n");
			}
			#endif
			return ptr;
		}

		bool operator==(decltype(nullptr)) const { return ptr == nullptr; }
		bool operator!=(decltype(nullptr)) const { return ptr != nullptr; }

		T *get() const {
			return ptr;
		}

		T *release() {
			T *tmp = ptr;
			ptr = nullptr;
			return tmp;
		}
};

template <typename T>
class UniquePtr<T[]> {
	T *ptr;

	public:
		UniquePtr() noexcept : ptr(nullptr) {}
		UniquePtr(decltype(nullptr)) noexcept : ptr(nullptr) {}
		UniquePtr(T *ptr) noexcept : ptr(ptr) {}
		UniquePtr(const UniquePtr &rhs) = delete;
		UniquePtr &operator=(const UniquePtr &rhs) = delete;
		UniquePtr(UniquePtr &&rhs) noexcept : ptr(rhs.ptr) {
			rhs.ptr = nullptr;
		}
		UniquePtr &operator=(UniquePtr &&rhs) noexcept {
			if (this != &rhs) {
				delete[] ptr;
				ptr = rhs.ptr;
				rhs.ptr = nullptr;
			}
			return *this;
		}
		~UniquePtr() { delete[] ptr; }

		explicit operator bool() const {
			return ptr != nullptr;
		}

		T &operator[](size_t i) const {
			#ifdef DEBUG
			if (ptr == nullptr) [[unlikely]] {
				fatalf("nullptr dereference\n");
			}
			#endif
			return ptr[i];
		}

		bool operator==(decltype(nullptr)) const { return ptr == nullptr; }

		T *get() const {
			return ptr;
		}

		T *release() {
			T *tmp = ptr;
			ptr = nullptr;
			return tmp;
		}
};

class StringView {
	const char *str;
	size_t size;

	public:
		constexpr StringView() noexcept : str(nullptr), size(0) {}
		constexpr StringView(decltype(nullptr)) noexcept : str(nullptr), size(0) {}
		constexpr StringView(const char *str) noexcept : str(str), size(__builtin_strlen(str)) {}
		constexpr StringView(const char *str, size_t length) noexcept : str(str), size(length) {}

		constexpr char operator[](size_t i) const {
			return str[i];
		}

		explicit operator bool() const {
			return str != nullptr;
		}

		constexpr size_t length() const {
			return size;
		}

		operator const char *() const {
			return str;
		}

		constexpr const char *c_str() const {
			return str;
		}

		constexpr bool operator==(decltype(nullptr)) const {
			return str == nullptr;
		}

		constexpr bool operator==(const StringView &rhs) const {
			if (size != rhs.size) {
				return false;
			}
			if (size == 0 || str == rhs.str) {
				return true;
			}
			if (str == nullptr || rhs.str == nullptr) {
				return false;
			}
			return __builtin_memcmp(str, rhs.str, size) == 0;
		}

		bool contains(const char *needle) const {
			const size_t needleSize = __builtin_strlen(needle);
			if (needleSize == 0) {
				return true;
			}
			if (needleSize > size) {
				return false;
			}
			for (size_t i = 0; i + needleSize <= size; i++) {
				if (__builtin_memcmp(str + i, needle, needleSize) == 0) {
					return true;
				}
			}
			return false;
		}

		constexpr bool endswith(const StringView &view) const {
			const size_t suffixSize = view.length();
			if (suffixSize > size) {
				return false;
			}
			return suffixSize == 0 || __builtin_memcmp(str + (size - suffixSize), view.c_str(), suffixSize) == 0;
		}

		constexpr bool startswith(const StringView &view) const {
			const size_t prefixSize = view.length();
			if (prefixSize > size) {
				return false;
			}
			return prefixSize == 0 || __builtin_memcmp(str, view.c_str(), prefixSize) == 0;
		}

		constexpr int32_t operator<=>(const StringView &rhs) const {
			const size_t common = size < rhs.size ? size : rhs.size;
			for (size_t i = 0; i < common; i++) {
				const unsigned char lhsChar = static_cast<unsigned char>(str[i]);
				const unsigned char rhsChar = static_cast<unsigned char>(rhs.str[i]);
				if (lhsChar != rhsChar) {
					return lhsChar < rhsChar ? -1 : 1;
				}
			}
			if (size == rhs.size) {
				return 0;
			}
			return size < rhs.size ? -1 : 1;
		}
};

constexpr StringView operator""_sv(const char *str, size_t len) {
	return {str, len};
}

class String {
	static constexpr size_t SSO_CAPACITY = 16;

	union StringBuf {
		char *ptr;
		char buf[SSO_CAPACITY];
	};

	StringBuf data;
	size_t size;
	size_t capacity;

	static constexpr size_t roundCapacity(size_t value) {
		const size_t remainder = value % SSO_CAPACITY;
		return remainder == 0 ? value : value + (SSO_CAPACITY - remainder);
	}

	bool isSso() const {
		return capacity == SSO_CAPACITY;
	}

	void grow(size_t target) {
		const size_t newCapacity = roundCapacity(target);
		if (newCapacity <= capacity) {
			return;
		}
		char *newData = new char[newCapacity];
		__builtin_memcpy(newData, buffer(), size);
		newData[size] = '\0';
		if (!isSso()) {
			delete[] data.ptr;
		}
		data.ptr = newData;
		capacity = newCapacity;
	}

	char *buffer() {
		return isSso() ? data.buf : data.ptr;
	}

	const char *buffer() const {
		return isSso() ? data.buf : data.ptr;
	}

	public:
		String() noexcept : data(), size(0), capacity(SSO_CAPACITY) {
			data.buf[0] = '\0';
		}

		String(const StringView &view) noexcept : size(view.length()), capacity(roundCapacity(view.length() + 1)) {
			if (isSso()) {
				if (size != 0) {
					__builtin_memcpy(data.buf, view.c_str(), size);
				}
				data.buf[size] = '\0';
			} else {
				data.ptr = new char[capacity];
				if (size != 0) {
					__builtin_memcpy(data.ptr, view.c_str(), size);
				}
				data.ptr[size] = '\0';
			}
		}

		String(const String &rhs) : size(rhs.size), capacity(rhs.capacity) {
			if (isSso()) {
				__builtin_memcpy(data.buf, rhs.data.buf, size < SSO_CAPACITY ? size + 1 : SSO_CAPACITY);
			} else {
				data.ptr = new char[capacity];
				__builtin_memcpy(data.ptr, rhs.data.ptr, size + 1);
			}
		}

		String &operator=(const String &rhs) {
			if (this == &rhs) {
				return *this;
			}
			if (capacity < rhs.size + 1) {
				char *newData = new char[rhs.capacity];
				__builtin_memcpy(newData, rhs.c_str(), rhs.size + 1);
				if (!isSso()) {
					delete[] data.ptr;
				}
				data.ptr = newData;
				capacity = rhs.capacity;
			} else {
				__builtin_memcpy(buffer(), rhs.c_str(), rhs.size + 1);
			}
			size = rhs.size;
			return *this;
		}

		String(String &&rhs) noexcept : size(rhs.size), capacity(rhs.capacity) {
			const bool rhsSso = rhs.isSso();
			if (rhsSso) {
				__builtin_memcpy(data.buf, rhs.data.buf, size < SSO_CAPACITY ? size + 1 : SSO_CAPACITY);
			} else {
				data.ptr = rhs.data.ptr;
			}
			rhs.size = 0;
			rhs.capacity = SSO_CAPACITY;
			rhs.data.buf[0] = '\0';
		}

		String &operator=(String &&rhs) noexcept {
			if (this == &rhs) {
				return *this;
			}
			if (!isSso()) {
				delete[] data.ptr;
			}
			const bool rhsSso = rhs.isSso();
			size = rhs.size;
			capacity = rhs.capacity;
			if (rhsSso) {
				__builtin_memcpy(data.buf, rhs.data.buf, size < SSO_CAPACITY ? size + 1 : SSO_CAPACITY);
			} else {
				data.ptr = rhs.data.ptr;
			}
			rhs.size = 0;
			rhs.capacity = SSO_CAPACITY;
			rhs.data.buf[0] = '\0';
			return *this;
		}

		~String() {
			if (!isSso()) {
				delete[] data.ptr;
			}
		}

		String &operator+=(const String &rhs) {
			const size_t count = rhs.length();
			const size_t newSize = size + count;
			if (newSize >= capacity) {
				grow(newSize + 1);
			}
			char *ptr = buffer();
			__builtin_memcpy(ptr + size, rhs.c_str(), count);
			size = newSize;
			ptr[size] = '\0';
			return *this;
		}

		String &operator+=(const StringView &rhs) {
			const size_t count = rhs.length();
			const size_t newSize = size + count;
			if (newSize >= capacity) {
				const size_t newCapacity = roundCapacity(newSize + 1);
				char *newData = new char[newCapacity];
				__builtin_memcpy(newData, buffer(), size);
				if (count != 0) {
					__builtin_memcpy(newData + size, rhs.c_str(), count);
				}
				newData[newSize] = '\0';
				if (!isSso()) {
					delete[] data.ptr;
				}
				data.ptr = newData;
				capacity = newCapacity;
				size = newSize;
				return *this;
			}
			char *ptr = buffer();
			if (count != 0) {
				__builtin_memcpy(ptr + size, rhs.c_str(), count);
			}
			size = newSize;
			ptr[size] = '\0';
			return *this;
		}

		String &operator+=(const char c) {
			const size_t newSize = size + 1;
			if (newSize >= capacity) {
				grow(newSize + 1);
			}
			char *ptr = buffer();
			ptr[size] = c;
			ptr[newSize] = '\0';
			size = newSize;
			return *this;
		}

		bool operator==(const StringView &rhs) const {
			if (size != rhs.length()) {
				return false;
			}
			return size == 0 || __builtin_memcmp(buffer(), rhs.c_str(), size) == 0;
		}

		bool operator==(const String &rhs) const {
			if (size != rhs.size) {
				return false;
			}
			return size == 0 || __builtin_memcmp(buffer(), rhs.buffer(), size) == 0;
		}

		const char *c_str() const {
			return buffer();
		}

		size_t length() const {
			return size;
		}

		operator StringView() const {
			return {buffer(), size};
		}

		void reserve(size_t requestedCapacity) {
			if (requestedCapacity > 0) {
				grow(requestedCapacity + 1);
			}
		}
};

template <typename T>
class Array {
	UniquePtr<T[]> ptr;
	size_t count;

	public:
		Array() noexcept : ptr(nullptr), count(0) {}
		Array(decltype(nullptr)) noexcept : ptr(nullptr), count(0) {}
		Array(size_t size) : ptr(new T[size]), count(size) {}
		Array(const Array &rhs) = delete;
		Array &operator=(const Array &rhs) = delete;
		Array(Array &&rhs) noexcept : ptr(rhs.ptr.release()), count(rhs.count) {
			rhs.count = 0;
		}
		Array &operator=(Array &&rhs) noexcept {
			if (this != &rhs) {
				ptr = rhs.ptr.release();
				count = rhs.count;
				rhs.count = 0;
			}
			return *this;
		}
		~Array() noexcept = default;

		size_t length() const {
			return count;
		}

		T &operator[](size_t i) const {
			#ifdef DEBUG
			if (i >= count) [[unlikely]] {
				fatalf("array index out of bounds\n");
			}
			#endif
			return ptr[i];
		}

		T *begin() const {
			return ptr.get();
		}

		T *end() const {
			return ptr.get() + count;
		}

		bool operator==(decltype(nullptr)) const {
			return ptr == nullptr;
		}

		size_t shrink(size_t newSize) {
			if (newSize < count) {
				count = newSize;
			}
			return count;
		}
};

template <typename T>
class List;

template <typename T>
class _List_iterator;

template <typename T>
class _List_node {
	friend class List<T>;
	friend class _List_iterator<T>;

	UniquePtr<_List_node<T>> next;
	T value;

	public:
		_List_node(_List_node<T> *next, const T &value) : next(next), value(value) {}
};

template <typename T>
class _List_iterator {
	_List_node<T> *node;

	public:
		_List_iterator(decltype(nullptr)) noexcept : node(nullptr) {}
		_List_iterator(_List_node<T> *node) noexcept : node(node) {}

		T &operator*() const {
			return node->value;
		}

		_List_iterator<T> &operator++() {
			node = node->next.get();
			return *this;
		}

		bool operator!=(const _List_iterator<T> &rhs) const {
			return node != rhs.node;
		}
};

template <typename T>
class List {
	UniquePtr<_List_node<T>> head;
	size_t count;

	public:
		List() noexcept : head(nullptr), count(0) {}
		List(List &&rhs) noexcept : head(rhs.head.release()), count(rhs.count) {
			rhs.count = 0;
		}
		List &operator=(List &&rhs) noexcept {
			if (this != &rhs) {
				head = rhs.head.release();
				count = rhs.count;
				rhs.count = 0;
			}
			return *this;
		}

		size_t length() const {
			return count;
		}

		T &push_front(const T &value) {
			head = new _List_node<T>(head.release(), value);
			count++;
			return head->value;
		}

		_List_iterator<T> begin() const {
			return head.get();
		}

		_List_iterator<T> end() const {
			return nullptr;
		}
};
