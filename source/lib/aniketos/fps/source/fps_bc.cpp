/* Copyright (C) 2026 OnionHEN / LightningMods */
#include <aniketos/fps_bc.hpp>

#include <aniketos/hde64.h>
#include <aniketos/proc_dmap.h>

#include <hijacker.hpp>
#include <ps5/kernel.h>

#include <cstdint>
#include <cstring>
#include <sys/mman.h>

namespace aniketos::fps {
namespace {

constexpr uint32_t kHookMin = 14;
constexpr size_t kPrologueRead = 32;
constexpr size_t kCounterBytes = 8;
constexpr size_t kIncBytes = 6;
constexpr size_t kJmpBytes = 14;
constexpr intptr_t kPageSize = 0x4000;

constexpr const char *kNidNames[] = {
    "Ga6r7H6Y0RI",
    "xbxNatawohc",
    "jRcI8VcgTz4",
    "zwY0YV91TTI",
};

bool nid_matches(const StringView &name, const char *nid) {
  const size_t want = __builtin_strlen(nid);
  if (name.length() < want)
    return false;
  if (__builtin_memcmp(name.c_str(), nid, want) != 0)
    return false;
  return name.length() == want || name[want] == '#';
}

void set_status(BcHookStatus *out, BcHookStatus status) {
  if (out)
    *out = status;
}

bool va_mapped(pid_t pid, uint64_t va) {
  aniketos_proc_dmap_ctx ctx{};
  if (aniketos_proc_dmap_init(pid, &ctx) != 0)
    return false;
  uint64_t phys = 0;
  return aniketos_proc_translate(&ctx, va, &phys, nullptr) == 0;
}

uint64_t resolve_gnm_symbol(SharedLib *lib) {
  RtldMeta *meta = lib->getMetaData();
  if (!meta)
    return 0;
  const auto &symbols = meta->getSymbolTable();
  const size_t count = symbols.length();
  for (const char *nid : kNidNames) {
    for (size_t i = 0; i < count; ++i) {
      const auto sym = symbols[i];
      if (!sym.exported())
        continue;
      if (nid_matches(sym.name(), nid))
        return sym.vaddr();
    }
  }
  return 0;
}

}

struct BcGnmHook::Impl {
  UniquePtr<Hijacker> hijacker;
  UniquePtr<SharedLib> gnm;
};

const char *bc_hook_status_name(BcHookStatus status) {
  switch (status) {
  case BcHookStatus::NotAttempted:
    return "not-attempted";
  case BcHookStatus::Ok:
    return "ok";
  case BcHookStatus::ProcessGone:
    return "process-gone";
  case BcHookStatus::HijackFailed:
    return "hijack-failed";
  case BcHookStatus::GnmDriverNotFound:
    return "gnm-driver-not-found";
  case BcHookStatus::SymbolNotFound:
    return "symbol-not-found";
  case BcHookStatus::DisasmFailed:
    return "disasm-failed";
  case BcHookStatus::AllocFailed:
    return "alloc-failed";
  case BcHookStatus::MprotectFailed:
    return "mprotect-failed";
  case BcHookStatus::WriteFailed:
    return "write-failed";
  case BcHookStatus::ReadFailed:
    return "read-failed";
  }
  return "unknown";
}

BcGnmHook::~BcGnmHook() { reset(); }

void BcGnmHook::reset() {
  delete impl_;
  impl_ = nullptr;
  pid_ = -1;
  target_va_ = 0;
  counter_va_ = 0;
  hook_len_ = 0;
  installed_ = false;
}

BcHookStatus BcGnmHook::install(pid_t pid) {
  reset();
  if (pid <= 0)
    return BcHookStatus::ProcessGone;

  impl_ = new Impl();
  Impl &im = *impl_;

  im.hijacker = Hijacker::getHijacker(pid);
  if (im.hijacker == nullptr) {
    reset();
    return BcHookStatus::HijackFailed;
  }

  uint64_t target_va = 0;
  bool found_gnm_driver = false;
  for (auto lib : im.hijacker->getLibs()) {
    StringView path = lib->getPath();
    if (!path.contains("GnmDriver") && !path.contains("gnmdriver"))
      continue;
    found_gnm_driver = true;
    target_va = resolve_gnm_symbol(lib.get());
    if (target_va != 0) {
      im.gnm = lib.release();
      break;
    }
  }
  if (target_va == 0) {
    reset();
    return found_gnm_driver ? BcHookStatus::SymbolNotFound
                            : BcHookStatus::GnmDriverNotFound;
  }

  uint8_t code[kPrologueRead]{};
  if (!im.hijacker->read(target_va, code, sizeof(code))) {
    reset();
    return BcHookStatus::ReadFailed;
  }

  uint32_t hook_len = 0;
  while (hook_len < kHookMin) {
    hde64s hs{};
    const uint32_t n = hde64_disasm(code + hook_len, &hs);
    if (n == 0 || (hs.flags & F_ERROR)) {
      reset();
      return BcHookStatus::DisasmFailed;
    }
    hook_len += n;
    if (hook_len > kPrologueRead) {
      reset();
      return BcHookStatus::DisasmFailed;
    }
  }

  ProcessMemoryAllocator text_alloc = im.hijacker->getTextAllocator();
  ProcessMemoryAllocator data_alloc = im.hijacker->getDataAllocator();
  const size_t tramp_size =
      static_cast<size_t>(hook_len) + kIncBytes + kJmpBytes;

  uint64_t tramp_va = text_alloc.allocate(tramp_size);
  uint64_t counter_va = data_alloc.allocate(kCounterBytes);

  if (!va_mapped(pid, tramp_va) || !va_mapped(pid, counter_va)) {
    const SharedLibSection *text_section = im.gnm->getTextSection();
    const SharedLibSection *data_section = im.gnm->getDataSection();
    if (!text_section || !data_section) {
      reset();
      return BcHookStatus::AllocFailed;
    }
    text_alloc = ProcessMemoryAllocator(text_section);
    data_alloc = ProcessMemoryAllocator(data_section);
    tramp_va = text_alloc.allocate(tramp_size);
    counter_va = data_alloc.allocate(kCounterBytes);
    if (!va_mapped(pid, tramp_va) || !va_mapped(pid, counter_va)) {
      reset();
      return BcHookStatus::AllocFailed;
    }
  }

  uint8_t block[64]{};
  uint8_t *p = block;
  std::memcpy(p, code, hook_len);
  p += hook_len;
  *p++ = 0xFF;
  *p++ = 0x05;
  const int64_t disp64 =
      static_cast<int64_t>(counter_va) -
      static_cast<int64_t>(tramp_va + hook_len + kIncBytes);
  if (disp64 < INT32_MIN || disp64 > INT32_MAX) {
    reset();
    return BcHookStatus::AllocFailed;
  }
  const int32_t disp = static_cast<int32_t>(disp64);
  std::memcpy(p, &disp, sizeof(disp));
  p += sizeof(disp);
  *p++ = 0xFF;
  *p++ = 0x25;
  const uint32_t zero = 0;
  std::memcpy(p, &zero, sizeof(zero));
  p += sizeof(zero);
  const uint64_t back = target_va + hook_len;
  std::memcpy(p, &back, sizeof(back));
  p += sizeof(back);
  const size_t block_bytes = static_cast<size_t>(p - block);

  constexpr int kRwx = PROT_READ | PROT_WRITE | PROT_EXEC;
  constexpr int kRx = PROT_READ | PROT_EXEC;
  const intptr_t tramp_page =
      static_cast<intptr_t>(tramp_va) & ~(kPageSize - 1);
  const intptr_t target_page =
      static_cast<intptr_t>(target_va) & ~(kPageSize - 1);

  if (kernel_mprotect(pid, tramp_page, kPageSize, kRwx) != 0) {
    reset();
    return BcHookStatus::MprotectFailed;
  }
  if (kernel_mprotect(pid, target_page, kPageSize, kRwx) != 0) {
    reset();
    return BcHookStatus::MprotectFailed;
  }

  const uint64_t zero64 = 0;
  if (aniketos_proc_copyin(pid, counter_va, &zero64, sizeof(zero64)) != 0) {
    reset();
    return BcHookStatus::WriteFailed;
  }

  if (aniketos_proc_copyin(pid, tramp_va, block, block_bytes) != 0) {
    reset();
    return BcHookStatus::WriteFailed;
  }

  uint8_t patch[kJmpBytes] = {0xFF, 0x25, 0, 0, 0, 0};
  std::memcpy(patch + 6, &tramp_va, sizeof(tramp_va));
  if (aniketos_proc_copyin(pid, target_va, patch, sizeof(patch)) != 0) {
    reset();
    return BcHookStatus::WriteFailed;
  }

  (void)kernel_mprotect(pid, target_page, kPageSize, kRx);
  (void)kernel_mprotect(pid, tramp_page, kPageSize, kRx);

  pid_ = pid;
  target_va_ = target_va;
  counter_va_ = counter_va;
  hook_len_ = hook_len;
  installed_ = true;
  return BcHookStatus::Ok;
}

bool BcGnmHook::sample(uint64_t *count, BcHookStatus *status) {
  if (!count) {
    set_status(status, BcHookStatus::NotAttempted);
    return false;
  }
  if (!installed_) {
    set_status(status, BcHookStatus::NotAttempted);
    return false;
  }
  uint64_t value = 0;
  if (aniketos_proc_copyout(pid_, counter_va_, &value, sizeof(value)) != 0) {
    set_status(status, BcHookStatus::ReadFailed);
    return false;
  }
  *count = value;
  set_status(status, BcHookStatus::Ok);
  return true;
}

}
