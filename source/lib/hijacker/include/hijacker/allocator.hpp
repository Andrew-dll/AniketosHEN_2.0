#pragma once

#include "kernel/rtld.hpp"
#include "util.hpp"

class ProcessMemoryAllocator {
	static constexpr size_t ALIGNMENT = 0x10;
	static constexpr size_t ALIGNMENT_MASK = ALIGNMENT - 1;

	const SharedLibSection *section;
	size_t allocated;

	public:
		ProcessMemoryAllocator(decltype(nullptr)) : section(nullptr), allocated(0) {}
		ProcessMemoryAllocator(const SharedLibSection *section) : section(section), allocated(0) {}

		void release() {
			allocated = 0;
		}

		uintptr_t allocate(size_t size) {
			if (section == nullptr || size == 0 || size > SIZE_MAX - ALIGNMENT_MASK) {
				return 0;
			}
			const size_t alignedSize = (size + ALIGNMENT_MASK) & ~ALIGNMENT_MASK;
			if (alignedSize > section->sectionLength() - allocated) {
				return 0;
			}
			allocated += alignedSize;
			return section->end() - allocated;
		}

		operator bool() const {
			return section != nullptr;
		}

		bool operator==(decltype(nullptr)) const {
			return section == nullptr;
		}
};
