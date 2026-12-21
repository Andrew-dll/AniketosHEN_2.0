/* Copyright (C) 2026 OnionHEN / LightningMods */
#include <aniketos/fps_agc.hpp>
#include <aniketos/proc_dmap.h>

#include <ps5/kernel.h>

#include <cstdint>

namespace aniketos {
namespace fps {
namespace {

constexpr uint64_t kRingVa = 0xFE03B72ECULL;
constexpr uint32_t kRingSizeOffset = 0;
constexpr uint32_t kRingWriteIndexOffset = 4;
constexpr uint32_t kRingEntriesOffset = 0xC;
constexpr uint32_t kSlotSize = 32;
constexpr uint32_t kSlotCountOffset = 8;
constexpr uint32_t kDefaultRingSize = 64;
constexpr uint32_t kMaxRingSize = 0x1000;
constexpr uint32_t kWalkAllRingLimit = 100;
constexpr uint32_t kRecentSlotLimit = 4;
constexpr uint64_t kGlobalCounterOffset = 0x1AAC0;

void set_status(AgcSampleStatus *out, AgcSampleStatus status) {
  if (out)
    *out = status;
}

}

const char *agc_sample_status_name(AgcSampleStatus status) {
  switch (status) {
  case AgcSampleStatus::NotAttempted:
    return "not-attempted";
  case AgcSampleStatus::Ok:
    return "ok";
  case AgcSampleStatus::InvalidArgument:
    return "invalid-argument";
  case AgcSampleStatus::DmapInitFailed:
    return "dmap-init-failed";
  case AgcSampleStatus::RingSizeTranslateFailed:
    return "ring-size-translate-failed";
  case AgcSampleStatus::RingIndexTranslateFailed:
    return "ring-index-translate-failed";
  case AgcSampleStatus::RingEntriesTranslateFailed:
    return "ring-entries-translate-failed";
  case AgcSampleStatus::RingSizeReadFailed:
    return "ring-size-read-failed";
  case AgcSampleStatus::RingIndexReadFailed:
    return "ring-index-read-failed";
  case AgcSampleStatus::RingSlotTranslateFailed:
    return "ring-slot-translate-failed";
  case AgcSampleStatus::RingSlotReadFailed:
    return "ring-slot-read-failed";
  case AgcSampleStatus::RingNoNonzeroSlot:
    return "ring-no-nonzero-slot";
  case AgcSampleStatus::DriverHandleFailed:
    return "driver-handle-failed";
  case AgcSampleStatus::DriverBaseFailed:
    return "driver-base-failed";
  case AgcSampleStatus::GlobalTranslateFailed:
    return "global-translate-failed";
  case AgcSampleStatus::GlobalReadFailed:
    return "global-read-failed";
  }
  return "unknown";
}

void AgcSources::invalidate_cached_map() {
  global_va_ = 0;
  global_phys_ = 0;
  ring_size_phys_ = 0;
  write_idx_phys_ = 0;
  entries_phys_ = 0;
  ring_size_ = 0;
  ring_write_idx_ = 0;
  ring_ready_ = false;
  dmap_ = {};
}

void AgcSources::reset() {
  pid_ = -1;
  invalidate_cached_map();
}

bool AgcSources::sample_ring(pid_t pid, uint64_t *count,
                             AgcSampleStatus *status) {
  if (!count || pid <= 0) {
    set_status(status, AgcSampleStatus::InvalidArgument);
    return false;
  }

  if (pid_ != pid) {
    reset();
    pid_ = pid;
  }
  if (dmap_.pid != pid && aniketos_proc_dmap_init(pid, &dmap_) != 0) {
    set_status(status, AgcSampleStatus::DmapInitFailed);
    return false;
  }

  if (!ring_ready_) {
    if (aniketos_proc_translate(&dmap_, kRingVa + kRingSizeOffset,
                                &ring_size_phys_, nullptr) != 0) {
      set_status(status, AgcSampleStatus::RingSizeTranslateFailed);
      return false;
    }
    if (aniketos_proc_translate(&dmap_, kRingVa + kRingWriteIndexOffset,
                                &write_idx_phys_, nullptr) != 0) {
      set_status(status, AgcSampleStatus::RingIndexTranslateFailed);
      return false;
    }
    if (aniketos_proc_translate(&dmap_, kRingVa + kRingEntriesOffset,
                                &entries_phys_, nullptr) != 0) {
      set_status(status, AgcSampleStatus::RingEntriesTranslateFailed);
      return false;
    }
    if (aniketos_proc_copyout_phys(&dmap_, ring_size_phys_, &ring_size_,
                                   sizeof(ring_size_)) != 0) {
      invalidate_cached_map();
      set_status(status, AgcSampleStatus::RingSizeReadFailed);
      return false;
    }
    if (ring_size_ == 0 || ring_size_ > kMaxRingSize)
      ring_size_ = kDefaultRingSize;
    ring_ready_ = true;
  }

  const uint32_t ring_size = ring_size_;
  uint32_t write_idx = 0;
  if (aniketos_proc_copyout_phys(&dmap_, write_idx_phys_, &write_idx,
                                 sizeof(write_idx)) != 0) {
    invalidate_cached_map();
    set_status(status, AgcSampleStatus::RingIndexReadFailed);
    return false;
  }
  ring_write_idx_ = write_idx;

  const uint64_t entries_va = kRingVa + kRingEntriesOffset;
  const bool translate_slots = ring_size > kWalkAllRingLimit;
  uint64_t best = 0;
  bool found = false;
  bool slot_translate_failed = false;
  bool slot_read_failed = false;

  auto read_slot = [&](uint32_t slot) -> bool {
    const uint64_t slot_offset =
        static_cast<uint64_t>(slot) * kSlotSize + kSlotCountOffset;
    const uint64_t slot_va = entries_va + slot_offset;
    uint64_t slot_phys = entries_phys_ + slot_offset;
    uint64_t value = 0;
    if (translate_slots &&
        aniketos_proc_translate(&dmap_, slot_va, &slot_phys, nullptr) != 0) {
      slot_translate_failed = true;
      return false;
    }
    if (aniketos_proc_copyout_phys(&dmap_, slot_phys, &value, sizeof(value)) !=
        0) {
      slot_read_failed = true;
      return false;
    }
    if (value == 0)
      return false;
    if (!found || value > best)
      best = value;
    found = true;
    return true;
  };

  if (translate_slots) {
    for (uint32_t offset = 1; offset <= kRecentSlotLimit; ++offset) {
      const uint32_t slot = static_cast<uint32_t>(
          (static_cast<uint64_t>(write_idx) + ring_size - offset) % ring_size);
      if (read_slot(slot))
        break;
    }
  } else {
    for (uint32_t slot = 0; slot < ring_size; ++slot)
      (void)read_slot(slot);
  }

  if (!found) {
    invalidate_cached_map();
    if (slot_translate_failed)
      set_status(status, AgcSampleStatus::RingSlotTranslateFailed);
    else if (slot_read_failed)
      set_status(status, AgcSampleStatus::RingSlotReadFailed);
    else
      set_status(status, AgcSampleStatus::RingNoNonzeroSlot);
    return false;
  }
  *count = best;
  set_status(status, AgcSampleStatus::Ok);
  return true;
}

bool AgcSources::sample_global(pid_t pid, uint64_t *count,
                               AgcSampleStatus *status) {
  if (!count || pid <= 0) {
    set_status(status, AgcSampleStatus::InvalidArgument);
    return false;
  }

  if (pid_ != pid) {
    reset();
    pid_ = pid;
  }
  if (dmap_.pid != pid && aniketos_proc_dmap_init(pid, &dmap_) != 0) {
    set_status(status, AgcSampleStatus::DmapInitFailed);
    return false;
  }

  if (global_va_ == 0) {
    uint32_t handle = 0;
    if (kernel_dynlib_handle(pid, "libSceAgcDriver.sprx", &handle) != 0 ||
        handle == 0) {
      set_status(status, AgcSampleStatus::DriverHandleFailed);
      return false;
    }
    const intptr_t base = kernel_dynlib_mapbase_addr(pid, handle);
    if (base <= 0) {
      set_status(status, AgcSampleStatus::DriverBaseFailed);
      return false;
    }
    global_va_ = static_cast<uint64_t>(base) + kGlobalCounterOffset;
    if (aniketos_proc_translate(&dmap_, global_va_, &global_phys_, nullptr) !=
        0) {
      global_va_ = 0;
      global_phys_ = 0;
      set_status(status, AgcSampleStatus::GlobalTranslateFailed);
      return false;
    }
  }

  uint64_t value = 0;
  if (aniketos_proc_copyout_phys(&dmap_, global_phys_, &value, sizeof(value)) !=
      0) {
    invalidate_cached_map();
    set_status(status, AgcSampleStatus::GlobalReadFailed);
    return false;
  }
  *count = value;
  set_status(status, AgcSampleStatus::Ok);
  return true;
}

}
}
