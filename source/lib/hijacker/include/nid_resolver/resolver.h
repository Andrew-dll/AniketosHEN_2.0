#pragma once

#include <stddef.h>
#include <stdint.h>
#include <elf.h>
#include <string.h>

#ifdef __cplusplus
extern "C" {
#define restrict __restrict
#endif

typedef struct {
	size_t impl[3];
} resolver_t;

void resolver_init(resolver_t *restrict self);
void resolver_finalize(resolver_t *restrict self);
void resolver_move(resolver_t *restrict self, resolver_t *restrict rhs);
int resolver_reserve_library_memory(resolver_t *restrict self, size_t num_libraries);
int resolver_add_library(resolver_t *restrict self, uintptr_t imagebase, const Elf64_Sym *restrict symtab, size_t symtab_length, const char *restrict strtab);
int resolver_add_library_metadata(resolver_t *restrict self, uintptr_t imagebase, uintptr_t app_meta);
uintptr_t resolver_lookup_symbol(const resolver_t *restrict self, const char *restrict sym, size_t length);

#ifdef __cplusplus
}
class ManagedResolver : public resolver_t {

	public:
		ManagedResolver() noexcept {
			resolver_init(this);
		}
		ManagedResolver(const ManagedResolver &) = delete;
		ManagedResolver &operator=(const ManagedResolver &) = delete;
		ManagedResolver(ManagedResolver &&rhs) noexcept {
			resolver_init(this);
			resolver_move(this, &rhs);
		}
		ManagedResolver &operator=(ManagedResolver &&rhs) noexcept {
			resolver_move(this, &rhs);
			return *this;
		}
		~ManagedResolver() noexcept {
			resolver_finalize(this);
		}
		int reserve_library_memory(size_t num_libraries) noexcept {
			return resolver_reserve_library_memory(this, num_libraries);
		}
		int add_library(const uintptr_t imagebase, const Elf64_Sym *restrict symtab, const size_t symtab_length, const char *restrict strtab) noexcept {
			return resolver_add_library(this, imagebase, symtab, symtab_length, strtab);
		}
		int add_library_metadata(const uintptr_t imagebase, const uintptr_t app_meta) noexcept {
			return resolver_add_library_metadata(this, imagebase, app_meta);
		}
		uintptr_t lookup_symbol(const char *restrict sym, size_t length = 0) noexcept {
			if (length == 0) {
				length = strlen(sym);
			}
			return resolver_lookup_symbol(this, sym, length);
		}
};

#undef restrict
#endif
