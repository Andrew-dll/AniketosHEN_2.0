#pragma once

#include <stddef.h>
#include <string.h>

#ifdef __cplusplus
extern "C" {
#endif

#define ANIKETOS_ELF_SUFFIX ".elf"
#define ANIKETOS_ELF_SUFFIX_LEN 4

static inline int aniketos_elf_name_has_suffix(const char *name, size_t n) {
  return name != NULL && n >= (size_t)ANIKETOS_ELF_SUFFIX_LEN &&
         memcmp(name + n - (size_t)ANIKETOS_ELF_SUFFIX_LEN, ANIKETOS_ELF_SUFFIX,
                (size_t)ANIKETOS_ELF_SUFFIX_LEN) == 0;
}

static inline size_t aniketos_elf_name_stem_n(const char *name, size_t n) {
  if (aniketos_elf_name_has_suffix(name, n))
    return n - (size_t)ANIKETOS_ELF_SUFFIX_LEN;
  return n;
}

#ifdef __cplusplus
}
#endif
