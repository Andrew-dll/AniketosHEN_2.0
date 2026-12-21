/* Copyright (C) 2026 OnionHEN / LightningMods */

#include <aniketos/proc_dmap.h>

#include <ps5/kernel.h>

#include <cstdint>

namespace {

constexpr int kTopLevelShift = 39;
constexpr int kPageShift = 12;
constexpr int kPageTableShiftStep = 9;
constexpr uint64_t kPageTableEntriesMask = 0x1ff;
constexpr uint64_t kPtePresent = 1;
constexpr uint64_t kPteLarge = 128;
constexpr uint64_t kPhysAddressMask = (1ULL << 52) - 1ULL;
constexpr uint64_t kPageOffsetMask = (1ULL << kPageShift) - 1ULL;
constexpr uint64_t kPmapEntriesOffset = 0x20;

uint64_t pmap_offset(uint32_t firmware_version) {
  const uint32_t major =
      (firmware_version > 0xFFFFu) ? (firmware_version >> 16) : firmware_version;
  if (major <= 0x102u)
    return 0x2C0;
  if (major >= 0x600u)
    return 0x2E8;
  return 0x2E0;
}

bool resolve_process_dmap(pid_t pid, uint64_t &cr3, uint64_t &dmap) {
  const intptr_t proc = kernel_get_proc(pid);
  if (proc == 0)
    return false;

  uint64_t vmspace = 0;
  if (kernel_copyout(proc + KERNEL_OFFSET_PROC_P_VMSPACE, &vmspace,
                     sizeof(vmspace)) != 0 ||
      vmspace == 0)
    return false;

  uint64_t entries[2] = {};
  const uint64_t pmap = vmspace + pmap_offset(kernel_get_fw_version());
  if (kernel_copyout(static_cast<intptr_t>(pmap + kPmapEntriesOffset), entries,
                     sizeof(entries)) != 0)
    return false;
  const uint64_t pml4 = entries[0];
  const uint64_t cr3_value =
      entries[1] & kPhysAddressMask & ~kPageOffsetMask;
  if (pml4 == 0 || cr3_value == 0 || pml4 <= cr3_value ||
      (pml4 & kPageOffsetMask) != 0)
    return false;

  const uint64_t resolved_dmap = pml4 - cr3_value;
  if (resolved_dmap == 0)
    return false;

  cr3 = cr3_value;
  dmap = resolved_dmap;
  return true;
}

bool translate_virtual(uint64_t address, uint64_t dmap, uint64_t pml,
                       uint64_t &phys, uint64_t *phys_limit) {
  pml &= kPhysAddressMask & ~kPageOffsetMask;
  if (pml == 0)
    return false;
  for (int shift = kTopLevelShift; shift >= kPageShift;
       shift -= kPageTableShiftStep) {
    const uint64_t table_index = (address >> shift) & kPageTableEntriesMask;
    const uint64_t entry_address =
        dmap + pml + table_index * sizeof(uint64_t);
    uint64_t entry = 0;
    if (kernel_copyout(static_cast<intptr_t>(entry_address), &entry,
                       sizeof(entry)) != 0)
      return false;
    if ((entry & kPtePresent) == 0)
      return false;

    entry &= kPhysAddressMask;
    const bool large = (entry & kPteLarge) != 0;
    if (large && shift == kTopLevelShift)
      return false;
    if (large || shift == kPageShift) {
      const uint64_t offset_mask = (1ULL << shift) - 1ULL;
      const uint64_t translated =
          (entry & ~offset_mask) | (address & offset_mask);
      if (phys_limit != nullptr)
        *phys_limit = (translated | offset_mask) + 1ULL;
      phys = translated;
      return true;
    }
    pml = entry & ~kPageOffsetMask;
    if (pml == 0)
      return false;
  }
  return false;
}

int copy_via_dmap(pid_t pid, uint64_t address, void *buffer, size_t size,
                  bool write_to_process) {
  if (size > UINT64_MAX - address)
    return -1;

  uint64_t cr3 = 0;
  uint64_t dmap = 0;
  if (!resolve_process_dmap(pid, cr3, dmap))
    return -1;

  auto *cursor = static_cast<uint8_t *>(buffer);
  size_t remaining = size;
  while (remaining > 0) {
    uint64_t phys_limit = 0;
    uint64_t phys = 0;
    if (!translate_virtual(address, dmap, cr3, phys, &phys_limit))
      return -1;
    size_t chunk = static_cast<size_t>(phys_limit - phys);
    if (chunk > remaining)
      chunk = remaining;
    const intptr_t kernel_address = static_cast<intptr_t>(dmap + phys);
    const int result = write_to_process
                           ? kernel_copyin(cursor, kernel_address, chunk)
                           : kernel_copyout(kernel_address, cursor, chunk);
    if (result != 0)
      return -1;
    address += chunk;
    cursor += chunk;
    remaining -= chunk;
  }
  return 0;
}

}

extern "C" int aniketos_proc_copyout(pid_t pid, uint64_t va, void *dst,
                                     size_t n) {
  if (pid <= 0 || dst == nullptr || n == 0)
    return -1;
  return copy_via_dmap(pid, va, dst, n, false);
}

extern "C" int aniketos_proc_copyin(pid_t pid, uint64_t va, const void *src,
                                    size_t n) {
  if (pid <= 0 || src == nullptr || n == 0)
    return -1;
  return copy_via_dmap(pid, va, const_cast<void *>(src), n, true);
}

extern "C" int aniketos_proc_dmap_init(pid_t pid, aniketos_proc_dmap_ctx *ctx) {
  if (ctx == nullptr || pid <= 0)
    return -1;
  ctx->pid = 0;
  ctx->cr3 = 0;
  ctx->dmap = 0;
  if (!resolve_process_dmap(pid, ctx->cr3, ctx->dmap))
    return -1;
  ctx->pid = pid;
  return 0;
}

extern "C" int aniketos_proc_translate(const aniketos_proc_dmap_ctx *ctx,
                                       uint64_t va, uint64_t *phys,
                                       uint64_t *phys_limit) {
  if (ctx == nullptr || phys == nullptr || ctx->pid <= 0 || ctx->cr3 == 0 ||
      ctx->dmap == 0)
    return -1;
  uint64_t translated = 0;
  if (!translate_virtual(va, ctx->dmap, ctx->cr3, translated, phys_limit))
    return -1;
  *phys = translated;
  return 0;
}

extern "C" int aniketos_proc_copyout_phys(const aniketos_proc_dmap_ctx *ctx,
                                          uint64_t phys, void *dst, size_t n) {
  if (ctx == nullptr || ctx->pid <= 0 || ctx->dmap == 0 || dst == nullptr ||
      n == 0 || phys > UINT64_MAX - ctx->dmap || n > UINT64_MAX - phys)
    return -1;
  return kernel_copyout(static_cast<intptr_t>(ctx->dmap + phys), dst, n);
}
