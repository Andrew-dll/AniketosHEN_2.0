#include <aniketos/notify.h>
#include "cheats/cheat_applier.hpp"

#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <limits>
#include <vector>

#include "cheats/i_memory_backend.hpp"
#include "util_platform.h"

namespace aniketos::cheats {
namespace {

bool contains_token(const char *haystack, const char *needle) {
  return std::strstr(haystack, needle) != nullptr;
}

struct ResolvedPatch {
  aniketos_patch_t *patch = nullptr;
  uint64_t address = 0;
  size_t on_len = 0;
  size_t off_len = 0;
};

struct Snapshot {
  uint64_t address = 0;
  std::vector<uint8_t> bytes;
};

uint64_t range_end(uint64_t start, size_t length) {
  const uint64_t max = std::numeric_limits<uint64_t>::max();
  return length > max - start ? max : start + length;
}

bool ranges_overlap(uint64_t lhs_start, size_t lhs_length, uint64_t rhs_start,
                    size_t rhs_length) {
  if (lhs_length == 0 || rhs_length == 0) {
    return false;
  }
  return lhs_start < range_end(rhs_start, rhs_length) &&
         rhs_start < range_end(lhs_start, lhs_length);
}

std::string owner_file_key(const aniketos_cheat_file_t &file,
                           const std::string &source_key) {
  if (!source_key.empty()) {
    return source_key;
  }
  return "file@" + std::to_string(reinterpret_cast<uintptr_t>(&file));
}

std::string owner_for(const aniketos_cheat_file_t &file, int index,
                      const std::string &source_key) {
  return owner_file_key(file, source_key) + "#" + std::to_string(index);
}

uint64_t resolve_address(const aniketos_patch_t &patch, bool is_ps2,
                         uint64_t base) {
  if (is_ps2 || patch.absolute) {
    return patch.offset;
  }
  return base + patch.offset;
}

void fix_master_code(pid_t pid, bool is_ps2, aniketos_cheat_file_t &file,
                     aniketos_cheat_entry_t &entry, uint64_t base,
                     IMemoryBackend &memory) {
  if (file.cheats == nullptr || file.master_code_id < 0 ||
      static_cast<size_t>(file.master_code_id) >= file.cheat_count ||
      !contains_token(entry.name, "MC") || entry.patch_count != 1 ||
      entry.patches == nullptr || entry.patches[0].section == 0) {
    return;
  }
  aniketos_cheat_entry_t &master = file.cheats[file.master_code_id];
  if (&master == &entry || master.patch_count == 0 ||
      master.patches == nullptr) {
    return;
  }
  aniketos_patch_t &master_patch = master.patches[0];
  aniketos_patch_t &dependent_patch = entry.patches[0];
  const uint64_t master_address =
      resolve_address(master_patch, is_ps2, base);
  std::vector<uint8_t> buffer;
  if (master_patch.on_len > 0 &&
      master_patch.on_len <= ANIKETOS_MAX_PATCH_BYTES) {
    buffer.resize(master_patch.on_len);
    if (memory.read(pid, master_address, buffer.data(), master_patch.on_len) <
        0) {
      return;
    }
  }
  if (dependent_patch.off_len == 0) {
    dependent_patch.offset = master_patch.offset;
    return;
  }
  if (dependent_patch.off_len <= buffer.size()) {
    for (size_t i = 0; i <= buffer.size() - dependent_patch.off_len; ++i) {
      if (std::memcmp(buffer.data() + i, dependent_patch.off,
                      dependent_patch.off_len) == 0) {
        dependent_patch.offset = master_patch.offset + i;
        return;
      }
    }
  }
  dependent_patch.offset = ((master_patch.offset >> 8) << 8) |
                           (dependent_patch.offset & 0xff);
}

std::string status_tr(const char *key, ...) {
  char buf[384];
  va_list args;
  va_start(args, key);
  aniketos_notify_format(buf, sizeof(buf), 0, key, args);
  va_end(args);
  return buf;
}

const char *source_label(const std::string &source_key) {
  if (source_key.empty()) {
    return "-";
  }
  const size_t slash = source_key.find_last_of('/');
  if (slash != std::string::npos && slash + 1 < source_key.size()) {
    return source_key.c_str() + slash + 1;
  }
  return source_key.c_str();
}

bool is_master_dependent(const aniketos_cheat_file_t &file, int index) {
  if (file.cheats == nullptr || index < 0 ||
      static_cast<size_t>(index) >= file.cheat_count ||
      index == file.master_code_id) {
    return false;
  }
  const aniketos_cheat_entry_t &entry = file.cheats[index];
  return contains_token(entry.name, "MC") && entry.patch_count == 1 &&
         entry.patches != nullptr && entry.patches[0].section != 0;
}

}

int CheatApplier::toggle(const game_context_t &game, aniketos_cheat_file_t &file,
                         int index, std::string &status,
                         const std::string &source_key) {
  status.clear();
  if (file.cheats == nullptr || index < 0 ||
      static_cast<size_t>(index) >= file.cheat_count) {
    status = status_tr("notify.cheats.invalid_index");
    return -1;
  }

  aniketos_cheat_entry_t &entry = file.cheats[index];
  if (entry.patch_count != 0 && entry.patches == nullptr) {
    status = status_tr("notify.cheats.invalid_patch", entry.name);
    return -1;
  }
  const std::string owner = owner_for(file, index, source_key);
  const std::string file_key = owner_file_key(file, source_key);
  const uint32_t firmware = util_system_fw_major();
  if (firmware == 0) {
    status = status_tr("notify.cheats.fw_unavailable", entry.name);
    return -1;
  }

  auto backend = MemoryBackendFactory::create(firmware);
  if (!backend) {
    status = status_tr("notify.cheats.backend_unavailable", entry.name);
    return -1;
  }
  pid_t pid = game.pid;

  if (entry.module_name[0] == '\0' && game.process_name[0] != '\0') {
    std::snprintf(entry.module_name, sizeof(entry.module_name), "%s",
                  game.process_name);
  }

  util_module_info_t module{};
  util_module_info_t ps2_module{};
  if (util_find_module(pid, entry.module_name, &module) < 0) {
    pid_t fallback_pid = -1;
    if (util_find_module_in_app(game.appid, entry.module_name, &fallback_pid,
                                &module) < 0) {
      status = status_tr("notify.cheats.module_missing", entry.module_name);
      return -1;
    }
    pid = fallback_pid;
  }

  if (file.last_applied_pid != 0 && file.last_applied_pid != pid) {
    const pid_t stale_pid = file.last_applied_pid;
    for (size_t i = 0; i < file.cheat_count; ++i) {
      file.cheats[i].enabled = false;
    }
    file.master_code_id = -1;
    file.last_applied_pid = 0;
    active_ranges_.erase(
        std::remove_if(active_ranges_.begin(), active_ranges_.end(),
                       [stale_pid](const ActiveRange &range) {
                         return range.pid == stale_pid;
                       }),
        active_ranges_.end());
  }

  const bool is_ps2 =
      util_find_module(pid, "libScePs2EmuMenuDialog.sprx", &ps2_module) == 0;
  const uint64_t base = module.sections[0].vaddr;

  if (file.master_code_id < 0 &&
      (contains_token(entry.name, "Master Code") ||
       contains_token(entry.name, "Mastercode"))) {
    file.master_code_id = index;
  } else {
    fix_master_code(pid, is_ps2, file, entry, base, *backend);
  }

  std::vector<ResolvedPatch> resolved;
  resolved.reserve(entry.patch_count);
  for (size_t i = 0; i < entry.patch_count; ++i) {
    aniketos_patch_t &patch = entry.patches[i];
    const size_t reserve_len = std::max(patch.on_len, patch.off_len);
    if (reserve_len == 0 || reserve_len > ANIKETOS_MAX_PATCH_BYTES ||
        (!entry.enabled && patch.on_len == 0) ||
        (entry.enabled && patch.off_len == 0)) {
      status = status_tr("notify.cheats.invalid_patch", entry.name);
      return -1;
    }
    if (patch.is_asm) {
      status = status_tr("notify.cheats.asm_unassembled", entry.name);
      return -1;
    }
    resolved.push_back({&patch, resolve_address(patch, is_ps2, base),
                        patch.on_len, patch.off_len});
  }

  const bool enabling = !entry.enabled;
  if (enabling) {
    for (const ResolvedPatch &candidate : resolved) {
      const size_t candidate_len =
          std::max(candidate.on_len, candidate.off_len);
      for (const ActiveRange &active : active_ranges_) {
        std::string active_file_key = active.source_key;
        if (active_file_key.empty()) {
          const size_t hash = active.owner.rfind('#');
          if (hash != std::string::npos) {
            active_file_key = active.owner.substr(0, hash);
          }
        }
        const bool master_dependency =
            active_file_key == file_key &&
            ((active.cheat_index == file.master_code_id &&
              is_master_dependent(file, index)) ||
             (index == file.master_code_id &&
              is_master_dependent(file, active.cheat_index)));
        if (active.pid == pid && active.owner != owner && !master_dependency &&
            ranges_overlap(candidate.address, candidate_len, active.start,
                           active.length)) {
          char address[32];
          std::snprintf(address, sizeof(address), "%llx",
                        static_cast<unsigned long long>(active.start));
          status = status_tr("notify.cheats.conflict", entry.name,
                             active.cheat_name.c_str(),
                             source_label(active.source_key), address);
          return -1;
        }
      }
    }
  }

  std::vector<Snapshot> snapshots;
  snapshots.reserve(resolved.size());
  for (const ResolvedPatch &patch : resolved) {
    const size_t reserve_len = std::max(patch.on_len, patch.off_len);
    Snapshot snapshot;
    snapshot.address = patch.address;
    snapshot.bytes.resize(reserve_len);
    if (backend->read(pid, snapshot.address, snapshot.bytes.data(),
                      snapshot.bytes.size()) < 0) {
      status = status_tr("notify.cheats.snapshot_failed", entry.name);
      return -1;
    }
    snapshots.push_back(std::move(snapshot));
  }

  size_t touched_count = 0;
  for (size_t i = 0; i < resolved.size(); ++i) {
    const ResolvedPatch &resolved_patch = resolved[i];
    aniketos_patch_t &patch = *resolved_patch.patch;
    const uint8_t *data = enabling ? patch.on : patch.off;
    const size_t len = enabling ? patch.on_len : patch.off_len;

    ++touched_count;
    if (backend->write(pid, resolved_patch.address, data, len) < 0) {
      status = status_tr("notify.cheats.write_failed", entry.name);
      break;
    }

    uint8_t verify[ANIKETOS_MAX_PATCH_BYTES];
    bool ok = backend->read(pid, resolved_patch.address, verify, len) >= 0 &&
              std::memcmp(verify, data, len) == 0;
    if (!ok && enabling && !patch.code_cave_reloc) {
      if (backend->mapCodeCave(pid, resolved_patch.address, len) == 0 &&
          backend->write(pid, resolved_patch.address, data, len) >= 0 &&
          backend->read(pid, resolved_patch.address, verify, len) >= 0 &&
          std::memcmp(verify, data, len) == 0) {
        patch.code_cave_reloc = true;
        ok = true;
      }
    }
    if (!ok) {
      status = status_tr("notify.cheats.verify_failed", entry.name);
      break;
    }
  }

  if (touched_count != resolved.size() || !status.empty()) {
    for (size_t i = touched_count; i > 0; --i) {
      const Snapshot &snapshot = snapshots[i - 1];
      (void)backend->write(pid, snapshot.address, snapshot.bytes.data(),
                           snapshot.bytes.size());
    }
    if (status.empty()) {
      status = status_tr("notify.cheats.activation_failed", entry.name);
    }
    return -1;
  }

  entry.enabled = enabling;
  file.last_applied_pid = pid;
  if (enabling) {
    for (const ResolvedPatch &patch : resolved) {
      active_ranges_.push_back({pid, patch.address,
                                std::max(patch.on_len, patch.off_len), owner,
                                source_key, index, entry.name});
    }
  } else {
    active_ranges_.erase(
        std::remove_if(active_ranges_.begin(), active_ranges_.end(),
                       [&owner](const ActiveRange &range) {
                         return range.owner == owner;
                       }),
        active_ranges_.end());
  }
  status =
      std::string(entry.name) + (entry.enabled ? " -> enabled" : " -> disabled");
  return 0;
}

void CheatApplier::clearOwnership() { active_ranges_.clear(); }

}
