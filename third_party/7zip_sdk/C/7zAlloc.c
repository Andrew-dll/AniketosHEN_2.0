/* 7zAlloc.c -- Allocation functions for 7z processing
2023-03-04 : Igor Pavlov : Public domain */

#include "Precomp.h"

#include <stdlib.h>

#include "7zAlloc.h"

void *SzAlloc(ISzAllocPtr p, size_t size)
{
  UNUSED_VAR(p)
  if (size == 0)
    return 0;
  return malloc(size);
}

void SzFree(ISzAllocPtr p, void *address)
{
  UNUSED_VAR(p)
  free(address);
}

void *SzAllocTemp(ISzAllocPtr p, size_t size)
{
  return SzAlloc(p, size);
}

void SzFreeTemp(ISzAllocPtr p, void *address)
{
  SzFree(p, address);
}
