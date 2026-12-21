#include <elf.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "nid.h"

extern void kernel_copyout(uint64_t ksrc, void *dest, size_t length);

#define EXPORT_MASK 0x30
#define INTERNAL_LIBRARY_METADATA_OFFSET 0x28

typedef struct {
	uintptr_t symtab;
	uintptr_t symtab_size;
	uintptr_t strtab;
	uintptr_t strtab_size;
} InternalLibraryMetadata;

typedef struct {
	Nid nid;
	uint32_t index;
} NidKeyValue;

static_assert(sizeof(NidKeyValue) == NID_KEY_VALUE_LENGTH, "sizeof(NidKeyValue) != 16");

typedef struct {
	NidKeyValue *restrict nids;
	size_t size;
} NidMap;

typedef struct {
	uintptr_t imagebase;
	const Elf64_Sym *restrict symtab;
	size_t symtab_length;
	const char *restrict strtab;
	bool owns_memory;
} LibraryInfo;

typedef struct {
	LibraryInfo lib;
	NidMap nids;
} SymbolLookupTable;

typedef struct {
	SymbolLookupTable *restrict tables;
	size_t allocated_tables;
	size_t num_tables;
} resolver_t;

static int compare_nid(const Nid *restrict lhs, const Nid *restrict rhs) {
	if (lhs->data.low != rhs->data.low) {
		return lhs->data.low < rhs->data.low ? -1 : 1;
	}
	if (lhs->data.hi != rhs->data.hi) {
		return lhs->data.hi < rhs->data.hi ? -1 : 1;
	}
	return 0;
}

static int_fast64_t binary_search(const NidKeyValue *restrict entries, const size_t size, const Nid *restrict key) {
	int_fast64_t low = 0;
	int_fast64_t high = (int_fast64_t)size - 1;

	while (low <= high) {
		const int_fast64_t middle = (low + high) >> 1;
		const int comparison = compare_nid(&entries[middle].nid, key);

		if (comparison == 0) {
			return middle;
		}
		if (comparison < 0) {
			low = middle + 1;
		} else {
			high = middle - 1;
		}
	}
	return -(low + 1);
}

static NidKeyValue *insert_nid_at(NidMap *restrict self, const Nid *restrict key, const size_t index) {
	if (self->size > index) {
		memmove(self->nids + index + 1, self->nids + index, sizeof(NidKeyValue) * (self->size - index));
	}

	self->size++;
	NidKeyValue *entry = self->nids + index;
	entry->nid = *key;
	return entry;
}

static NidKeyValue *insert_nid(NidMap *restrict self, const Nid *restrict key) {
	const int_fast64_t index = binary_search(self->nids, self->size, key);
	if (index < 0) {
		return insert_nid_at(self, key, (size_t)(-index - 1));
	}
	return self->nids + index;
}

static const NidKeyValue *get_nid_entry(const NidMap *restrict self, const Nid *restrict key) {
	const int_fast64_t index = binary_search(self->nids, self->size, key);
	if (index < 0) {
		return NULL;
	}
	return self->nids + index;
}

static void destroy_nids(const NidMap *restrict self) {
	free(self->nids);
}

static void destroy_table(const SymbolLookupTable *restrict self) {
	if (self->lib.owns_memory) {
		free((void *)self->lib.symtab);
		free((void *)self->lib.strtab);
	}
	destroy_nids(&self->nids);
}

void resolver_init(resolver_t *restrict self) {
	*self = (resolver_t){
		.tables = NULL,
		.allocated_tables = 0,
		.num_tables = 0,
	};
}

void resolver_finalize(const resolver_t *restrict self) {
	for (size_t i = 0; i < self->num_tables; i++) {
		destroy_table(self->tables + i);
	}
	free(self->tables);
}

void resolver_move(resolver_t *restrict self, resolver_t *restrict rhs) {
	if (self == rhs) {
		return;
	}
	resolver_finalize(self);
	*self = *rhs;
	*rhs = (resolver_t){
		.tables = NULL,
		.allocated_tables = 0,
		.num_tables = 0,
	};
}

static bool is_exported(const Elf64_Sym *restrict sym) {
	return (sym->st_info & EXPORT_MASK) != 0 && sym->st_shndx != SHN_UNDEF;
}

uintptr_t resolver_lookup_symbol(const resolver_t *restrict self, const char *restrict sym, const size_t length) {
	const Nid nid = make_nid(sym, length);

	for (size_t i = 0; i < self->num_tables; i++) {
		const NidKeyValue *entry = get_nid_entry(&self->tables[i].nids, &nid);
		if (entry != NULL) {
			const Elf64_Sym *elf_sym = self->tables[i].lib.symtab + entry->index;
			if (is_exported(elf_sym)) {
				return self->tables[i].lib.imagebase + elf_sym->st_value;
			}
		}
	}
	return 0;
}

int resolver_reserve_library_memory(resolver_t *restrict self, const size_t num_libraries) {
	if (num_libraries <= self->allocated_tables) {
		return 0;
	}
	if (num_libraries > SIZE_MAX / sizeof(SymbolLookupTable)) {
		return -1;
	}

	SymbolLookupTable *tables = realloc(self->tables, num_libraries * sizeof(SymbolLookupTable));
	if (tables == NULL) {
		return -1;
	}

	self->tables = tables;
	self->allocated_tables = num_libraries;
	return 0;
}

static void fill_lookup_table(SymbolLookupTable *restrict table) {
	for (size_t i = 1; i < table->lib.symtab_length; i++) {
		const Elf64_Sym *restrict sym = table->lib.symtab + i;
		Nid nid;

		memcpy(nid.str, table->lib.strtab + sym->st_name, NID_LENGTH);
		nid.str[NID_LENGTH] = '\0';
		NidKeyValue *entry = insert_nid(&table->nids, &nid);
		entry->index = (uint32_t)i;
	}
}

static int init_lookup_table(SymbolLookupTable *restrict table, const uintptr_t imagebase, const Elf64_Sym *restrict symtab, const size_t symtab_length, const char *restrict strtab, const bool owns_memory) {
	if (symtab_length > SIZE_MAX / sizeof(NidKeyValue)) {
		return -1;
	}

	NidKeyValue *nids = NULL;
	if (symtab_length != 0) {
		nids = malloc(sizeof(NidKeyValue) * symtab_length);
		if (nids == NULL) {
			return -1;
		}
	}

	*table = (SymbolLookupTable){
		.lib = (LibraryInfo){
			.imagebase = imagebase,
			.symtab = symtab,
			.symtab_length = symtab_length,
			.strtab = strtab,
			.owns_memory = owns_memory,
		},
		.nids = (NidMap){
			.nids = nids,
			.size = 0,
		},
	};

	fill_lookup_table(table);
	return 0;
}

int resolver_add_library(resolver_t *restrict self, const uintptr_t imagebase, const Elf64_Sym *restrict symtab, const size_t symtab_length, const char *restrict strtab) {
	if (self->num_tables == self->allocated_tables) {
		if (resolver_reserve_library_memory(self, self->allocated_tables + 1) != 0) {
			return -1;
		}
	}

	if (init_lookup_table(self->tables + self->num_tables, imagebase, symtab, symtab_length, strtab, false) != 0) {
		return -1;
	}
	self->num_tables++;
	return 0;
}

int resolver_add_library_metadata(resolver_t *restrict self, const uintptr_t imagebase, const uintptr_t app_meta) {
	if ((intptr_t)app_meta >= 0) {
		return -1;
	}

	if (self->num_tables == self->allocated_tables) {
		if (resolver_reserve_library_memory(self, self->allocated_tables + 1) != 0) {
			return -1;
		}
	}

	InternalLibraryMetadata meta = {0};
	kernel_copyout(app_meta + INTERNAL_LIBRARY_METADATA_OFFSET, &meta, sizeof(meta));
	if (meta.symtab == 0 || meta.symtab_size < 2 * sizeof(Elf64_Sym) || meta.strtab == 0 || meta.strtab_size < NID_LENGTH + 1) {
		return -1;
	}

	Elf64_Sym *symtab = malloc(meta.symtab_size);
	if (symtab == NULL) {
		return -1;
	}

	kernel_copyout(meta.symtab, symtab, meta.symtab_size);
	if (symtab[1].st_name != 1) {
		free(symtab);
		return -1;
	}

	const size_t symtab_length = meta.symtab_size / sizeof(Elf64_Sym);
	for (size_t i = 1; i < symtab_length; i++) {
		if (symtab[i].st_name > meta.strtab_size - NID_LENGTH) {
			free(symtab);
			return -1;
		}
	}

	char *strtab = malloc(meta.strtab_size);
	if (strtab == NULL) {
		free(symtab);
		return -1;
	}

	kernel_copyout(meta.strtab, strtab, meta.strtab_size);
	if (strtab[1] == '\0') {
		free(symtab);
		free(strtab);
		return -1;
	}

	if (init_lookup_table(self->tables + self->num_tables, imagebase, symtab, symtab_length, strtab, true) != 0) {
		free(symtab);
		free(strtab);
		return -1;
	}
	self->num_tables++;
	return 0;
}
