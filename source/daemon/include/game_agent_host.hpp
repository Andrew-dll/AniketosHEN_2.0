/* Copyright (C) 2026 OnionHEN / LightningMods */
#pragma once

#include <aniketos/proc_dmap.h>
#include <ps5/kernel.h>
#include <ps5/mdbg.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <new>
#include <sys/sysctl.h>
#include <sys/types.h>
#include <sys/user.h>

namespace aniketos::daemon::game_agent {

inline bool sprx_loaded(pid_t pid, const char *name) {
  uint32_t handle = static_cast<uint32_t>(-1);
  return kernel_dynlib_handle(pid, name, &handle) == 0 &&
         handle != static_cast<uint32_t>(-1);
}

inline bool game_read(pid_t pid, uint64_t addr, void *buf, size_t len) {
  return mdbg_copyout(pid, static_cast<intptr_t>(addr), buf, len) == 0 ||
         aniketos_proc_copyout(pid, addr, buf, len) == 0;
}

inline bool game_write(pid_t pid, uint64_t addr, const void *buf, size_t len) {
  return mdbg_copyin(pid, buf, static_cast<intptr_t>(addr), len) == 0 ||
         aniketos_proc_copyin(pid, addr, buf, len) == 0;
}

template <typename Head, typename Match>
uint64_t find_page(pid_t pid, size_t size, Match match) {
  int mib[4] = {CTL_KERN, KERN_PROC, KERN_PROC_VMMAP, static_cast<int>(pid)};
  size_t bytes = 0;
  if (sysctl(mib, 4, nullptr, &bytes, nullptr, 0) != 0 || bytes == 0)
    return 0;
  bytes += 16 * 1024;
  const size_t capacity = bytes;
  std::unique_ptr<char[]> buffer(new (std::nothrow) char[capacity]);
  if (!buffer || sysctl(mib, 4, buffer.get(), &bytes, nullptr, 0) != 0)
    return 0;
  if (bytes > capacity)
    bytes = capacity;
  const char *const end = buffer.get() + bytes;
  constexpr size_t kEntryHeader =
      offsetof(kinfo_vmentry, kve_protection) +
      sizeof(kinfo_vmentry::kve_protection);
  for (const char *cursor = buffer.get(); cursor < end;) {
    if (static_cast<size_t>(end - cursor) < kEntryHeader)
      break;
    const auto *entry = reinterpret_cast<const kinfo_vmentry *>(cursor);
    const int record_size = entry->kve_structsize;
    if (record_size < static_cast<int>(kEntryHeader) ||
        static_cast<size_t>(record_size) >
            static_cast<size_t>(end - cursor))
      break;
    cursor += record_size;
    constexpr int kRequiredProtection = KVME_PROT_READ | KVME_PROT_WRITE;
    if ((entry->kve_protection & kRequiredProtection) !=
            kRequiredProtection ||
        (entry->kve_protection & KVME_PROT_EXEC) ||
        entry->kve_end <= entry->kve_start ||
        entry->kve_end - entry->kve_start < size)
      continue;
    Head head{};
    if (game_read(pid, entry->kve_start, &head, sizeof(head)) && match(head))
      return entry->kve_start;
  }
  return 0;
}

inline uint32_t elf_checksum(const uint8_t *elf, int size) {
  uint32_t hash = 2166136261u;
  for (int i = 0; i < size; ++i)
    hash = (hash ^ elf[i]) * 16777619u;
  return hash != 0 ? hash : 1u;
}

}
