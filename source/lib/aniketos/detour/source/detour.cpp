/* Copyright (C) 2025 OnionHEN / LightningMods

This program is free software; you can redistribute it and/or modify it
under the terms of the GNU General Public License as published by the
Free Software Foundation; either version 3, or (at your option) any
later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program; see the file COPYING. If not, see
<http://www.gnu.org/licenses/>.  */

#include <aniketos/detour.h>
#include <aniketos/hotpatch.h>

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>

#include <aniketos/trampoline_arena.hpp>
#include <aniketos/x64_relocator.h>

#include <machine/param.h>
#include <ps5/kernel.h>
#include <sys/mman.h>
#include <unistd.h>

extern int (*sceKernelMprotect)(void *addr, size_t len, int prot)
    __attribute__((weak));

namespace {

constexpr int kProtRwx = PROT_EXEC | PROT_READ | PROT_WRITE;
constexpr size_t kMaxX64InstructionLength = 15;
constexpr size_t kRelocationReadLength =
    HOOK_LENGTH + kMaxX64InstructionLength - 1;
constexpr size_t kTrampolineCapacity = ANIKETOS_X64_TRAMPOLINE_CAPACITY;
constexpr uint8_t kDetourPrefix[] = {0xff, 0x25, 0, 0, 0, 0};

struct alignas(16) AtomicPatchBlock {
  uint64_t low;
  uint64_t high;
};

static_assert(sizeof(AtomicPatchBlock) == ANIKETOS_X64_ATOMIC_PATCH_SIZE);

uintptr_t page_align_down(uintptr_t addr) {
  return addr & ~static_cast<uintptr_t>(PAGE_MASK);
}

int mprotect_user(void *addr, size_t len) {
  if (&sceKernelMprotect == nullptr || sceKernelMprotect == nullptr)
    return -1;
  return sceKernelMprotect(addr, len, kProtRwx);
}

int mprotect_rwx(void *addr, size_t len) {
  if (!addr || len == 0)
    return -1;
  const uintptr_t start = reinterpret_cast<uintptr_t>(addr);
  if (start > std::numeric_limits<uintptr_t>::max() - (len - 1))
    return -1;
  if (mprotect_user(addr, len) >= 0)
    return 0;
  return kernel_mprotect(getpid(), start, len, kProtRwx) == 0 ? 0 : -1;
}

int mprotect_range_rwx(uintptr_t addr, size_t len) {
  if (len == 0 ||
      addr > std::numeric_limits<uintptr_t>::max() - (len - 1))
    return -1;
  const uintptr_t start = page_align_down(addr);
  const uintptr_t last_page = page_align_down(addr + len - 1);
  if (last_page > std::numeric_limits<uintptr_t>::max() - PAGE_SIZE)
    return -1;
  const uintptr_t end = last_page + PAGE_SIZE;
  return mprotect_rwx(reinterpret_cast<void *>(start),
                      static_cast<size_t>(end - start));
}

bool protect_trampoline_arena(void *address, size_t length) {
  return mprotect_rwx(address, length) == 0;
}

aniketos::TrampolineArena g_trampoline_arena(protect_trampoline_arena);

bool compare_exchange_patch(uintptr_t address,
                            const aniketos_x64_atomic_patch &patch) {
  if ((address % alignof(AtomicPatchBlock)) != 0)
    return false;

  AtomicPatchBlock expected{};
  AtomicPatchBlock desired{};
  std::memcpy(&expected, patch.expected, sizeof(expected));
  std::memcpy(&desired, patch.desired, sizeof(desired));

  unsigned char exchanged = 0;
  auto *target = reinterpret_cast<volatile AtomicPatchBlock *>(address);
  __asm__ volatile("lock; cmpxchg16b %1; sete %0"
                   : "=q"(exchanged), "+m"(*target), "+a"(expected.low),
                     "+d"(expected.high)
                   : "b"(desired.low), "c"(desired.high)
                   : "cc", "memory");
  return exchanged != 0;
}

std::atomic<aniketos_detour_observer> g_observer{nullptr};

struct Reason {
  char text[96] = "";
  void set(const char *value) {
    std::snprintf(text, sizeof(text), "%s", value);
  }
};

void report(uint64_t address, bool ok, const Reason &reason) {
  aniketos_detour_observer observer =
      g_observer.load(std::memory_order_acquire);
  if (observer)
    observer(address, ok ? 1 : 0, ok ? "" : reason.text);
}

bool prepare(uint64_t address, void *destination, DetourHandle *handle,
             Reason *why) {
  if (!address || !destination || !handle) {
    why->set(!address     ? "null target address"
             : !destination ? "null hook"
                            : "null handle");
    return false;
  }

  *handle = DetourHandle{};

  if ((address % ANIKETOS_X64_ATOMIC_PATCH_SIZE) != 0) {
    why->set("target not 16-byte aligned");
    return false;
  }

  if (mprotect_range_rwx(address, kRelocationReadLength) < 0) {
    why->set("protect failed (target not made RWX)");
    return false;
  }

  if (std::memcmp(reinterpret_cast<const void *>(address), kDetourPrefix,
                  sizeof(kDetourPrefix)) == 0) {
    why->set("already hooked");
    return false;
  }

  aniketos_x64_atomic_patch patch{};
  if (!aniketos_x64_build_atomic_patch(
          address, reinterpret_cast<const uint8_t *>(address),
          reinterpret_cast<uintptr_t>(destination), &patch)) {
    why->set("atomic patch build failed");
    return false;
  }

  void *trampoline = g_trampoline_arena.allocate_near(kTrampolineCapacity,
                                                      address);
  if (!trampoline) {
    why->set("trampoline alloc failed (no slot within rel32)");
    return false;
  }

  aniketos_x64_relocate_result relocation{};
  if (!aniketos_x64_relocate(
          reinterpret_cast<const uint8_t *>(address), address,
          reinterpret_cast<uint8_t *>(trampoline),
          reinterpret_cast<uintptr_t>(trampoline), HOOK_LENGTH,
          kTrampolineCapacity, &relocation)) {
    std::snprintf(why->text, sizeof(why->text),
                  "relocation failed at +%zu: %s", relocation.error_offset,
                  aniketos_x64_relocate_error_string(relocation.error));
    return false;
  }

  handle->target = address;
  handle->destination = destination;
  handle->trampoline = trampoline;
  handle->trampoline_capacity = kTrampolineCapacity;
  handle->stolen_size = relocation.source_size;
  handle->emitted_size = relocation.trampoline_size;
  handle->patch = patch;
  handle->prepared = true;
  return true;
}

bool commit(DetourHandle *handle, Reason *why) {
  if (!handle || !handle->prepared || handle->committed) {
    why->set("commit of an unprepared or committed handle");
    return false;
  }

  if (!compare_exchange_patch(handle->target, handle->patch)) {
    why->set("target changed during commit (cmpxchg16b failed)");
    return false;
  }

  handle->committed = true;
  return true;
}

}

extern "C" void aniketos_detour_set_observer(aniketos_detour_observer observer) {
  g_observer.store(observer, std::memory_order_release);
}

void ReadMemory(uint64_t address, void *buffer, int length) {
  std::memcpy(buffer, reinterpret_cast<void *>(address), length);
}

void WriteMemory(uint64_t address, void *buffer, int length) {
  std::memcpy(reinterpret_cast<void *>(address), buffer, length);
}

void PatchInJump(uint64_t address, void *destination) {
  if (!address || !destination)
    return;
  (void)DetourFunction(address, destination);
}

bool PrepareDetour(uint64_t address, void *destination, DetourHandle *handle) {
  Reason why;
  return prepare(address, destination, handle, &why);
}

bool CommitDetour(DetourHandle *handle) {
  Reason why;
  return commit(handle, &why);
}

void AbortDetour(DetourHandle *handle) {
  if (handle)
    *handle = DetourHandle{};
}

bool InstallDetour(uint64_t address, void *destination,
                   void **original_storage) {
  DetourHandle handle{};
  Reason why;
  if (!prepare(address, destination, &handle, &why)) {
    report(address, false, why);
    return false;
  }

  if (original_storage)
    *original_storage = handle.trampoline;

  if (!commit(&handle, &why)) {
    if (original_storage)
      *original_storage = nullptr;
    AbortDetour(&handle);
    report(address, false, why);
    return false;
  }

  report(address, true, why);
  return true;
}

void *DetourFunction(uint64_t address, void *destination) {
  DetourHandle handle{};
  Reason why;
  if (!prepare(address, destination, &handle, &why) ||
      !commit(&handle, &why)) {
    AbortDetour(&handle);
    report(address, false, why);
    return nullptr;
  }

  report(address, true, why);
  return handle.trampoline;
}
