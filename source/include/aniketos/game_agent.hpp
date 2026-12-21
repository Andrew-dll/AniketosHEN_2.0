#pragma once

#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#include <sys/sysctl.h>
#include <sys/types.h>
#include <sys/user.h>

#include <ps5/kernel.h>

extern "C" {
int sceKernelGetModuleList(int32_t *handles, size_t max, size_t *count);
int sceKernelQueryMemoryProtection(void *address, void **start, void **end,
                                   uint32_t *prot);
}

namespace aniketos::game_agent {

constexpr size_t kPageSize = 0x4000;
constexpr size_t kMaxModules = 256;
constexpr size_t kModuleNameSize = 256;
constexpr uint32_t kMaxSegments = 4;

struct ModuleSegment {
  uint64_t address;
  uint32_t size;
  int32_t prot;
};

struct ModuleInfo {
  uint64_t size;
  char name[kModuleNameSize];
  ModuleSegment segments[kMaxSegments];
  uint32_t segment_count;
  uint8_t fingerprint[20];
};
static_assert(sizeof(ModuleInfo) == 0x160, "SceKernelModuleInfo");
extern "C" int sceKernelGetModuleInfo(int32_t handle, ModuleInfo *info);

inline bool Mapped(uint64_t address, uint32_t *prot, uint64_t *end = nullptr) {
  void *start = nullptr;
  void *last = nullptr;
  if (sceKernelQueryMemoryProtection(reinterpret_cast<void *>(address), &start,
                                     &last, prot) != 0)
    return false;
  if (end)
    *end = reinterpret_cast<uint64_t>(last);
  return true;
}

inline bool Readable(uint64_t address, size_t length, uint32_t *prot) {
  uint64_t end = 0;
  if (!Mapped(address, prot, &end) || !(*prot & PROT_READ))
    return false;
  return address <= end && length <= end - address;
}

template <typename Write>
bool WriteSlot(uint64_t slot, uint32_t prot, Write write) {
  const uint64_t page = slot & ~uint64_t(kPageSize - 1);
  const bool was_writable = prot & PROT_WRITE;
  if (!was_writable && kernel_mprotect(getpid(), page, kPageSize,
                                       PROT_READ | PROT_WRITE) != 0)
    return false;
  write();
  if (!was_writable)
    kernel_mprotect(getpid(), page, kPageSize, prot);
  return true;
}

inline void SwapSlot(uint64_t *slot, uint64_t from, uint64_t to) {
  const uint64_t address = reinterpret_cast<uint64_t>(slot);
  uint32_t prot = 0;
  if (!Mapped(address, &prot))
    return;
  WriteSlot(address, prot, [slot, from, to] {
    uint64_t expected = from;
    __atomic_compare_exchange_n(slot, &expected, to, false, __ATOMIC_ACQ_REL,
                                __ATOMIC_RELAXED);
  });
}

inline bool SystemModule(const char *name) {
  const size_t length = strnlen(name, kModuleNameSize);
  return length >= 5 && memcmp(name + length - 5, ".sprx", 5) == 0;
}

inline bool GetModuleInfo(int32_t handle, ModuleInfo *info) {
  memset(info, 0, sizeof(*info));
  info->size = sizeof(*info);
  return sceKernelGetModuleInfo(handle, info) == 0;
}

inline size_t ListModules(int32_t *handles) {
  size_t count = 0;
  if (sceKernelGetModuleList(handles, kMaxModules, &count) == 0 &&
      count <= kMaxModules)
    return count;
  count = 0;
  for (int32_t handle = 0; handle < static_cast<int32_t>(kMaxModules);
       ++handle) {
    ModuleInfo info;
    if (GetModuleInfo(handle, &info))
      handles[count++] = handle;
  }
  return count;
}

template <typename Visit>
void ForEachGameSegment(const int32_t *handles, size_t count, Visit visit) {
  for (size_t i = 0; i < count; ++i) {
    ModuleInfo info;
    if (!GetModuleInfo(handles[i], &info) || SystemModule(info.name))
      continue;
    const uint32_t segments =
        info.segment_count < kMaxSegments ? info.segment_count : kMaxSegments;
    for (uint32_t s = 0; s < segments; ++s) {
      const ModuleSegment &segment = info.segments[s];
      if ((segment.prot & PROT_EXEC) || !(segment.prot & PROT_READ))
        continue;
      if (!visit(segment, info.name))
        return;
    }
  }
}

template <typename Match> uint64_t FindPage(size_t size, Match match) {
  int mib[4] = {CTL_KERN, KERN_PROC, KERN_PROC_VMMAP, getpid()};
  size_t bytes = 0;
  if (sysctl(mib, 4, nullptr, &bytes, nullptr, 0) != 0 || !bytes)
    return 0;
  bytes += 16 * 1024;
  const size_t buffer_size = bytes;
  void *buffer = mmap(nullptr, buffer_size, PROT_READ | PROT_WRITE,
                      MAP_ANON | MAP_PRIVATE, -1, 0);
  if (buffer == MAP_FAILED)
    return 0;
  uint64_t found = 0;
  if (sysctl(mib, 4, buffer, &bytes, nullptr, 0) == 0) {
    if (bytes > buffer_size)
      bytes = buffer_size;
    char *cursor = static_cast<char *>(buffer);
    char *const buffer_end = cursor + bytes;
    constexpr size_t kEntryHeader =
        offsetof(kinfo_vmentry, kve_protection) +
        sizeof(kinfo_vmentry::kve_protection);
    while (static_cast<size_t>(buffer_end - cursor) >= kEntryHeader) {
      const auto *entry = reinterpret_cast<const kinfo_vmentry *>(cursor);
      const int record_size = entry->kve_structsize;
      if (record_size < static_cast<int>(kEntryHeader) ||
          static_cast<size_t>(record_size) >
              static_cast<size_t>(buffer_end - cursor))
        break;
      cursor += record_size;
      const uint64_t start = entry->kve_start;
      uint32_t prot = 0;
      if ((entry->kve_protection & (PROT_READ | PROT_WRITE)) !=
              (PROT_READ | PROT_WRITE) ||
          (entry->kve_protection & PROT_EXEC) || entry->kve_end < start ||
          entry->kve_end - start < size || !Readable(start, size, &prot))
        continue;
      if (match(start)) {
        found = start;
        break;
      }
    }
  }
  munmap(buffer, buffer_size);
  return found;
}

}
