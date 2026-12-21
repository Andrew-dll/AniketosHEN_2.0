/* Copyright (C) 2025 OnionHEN / LightningMods */

extern "C" {
#include <aniketos/proc_query.h>
}

#include "freebsd-helper.h"

#include <cstdlib>
#include <cstring>
#include <sys/sysctl.h>

namespace {

constexpr size_t kAppInfoBufferSize = 128;

aniketos_get_process_name_fn get_process_name_hook = nullptr;
aniketos_get_app_info_fn get_app_info_hook = nullptr;
aniketos_get_bigapp_id_fn get_bigapp_id_hook = nullptr;

class ProcessSnapshot {
 public:
  ProcessSnapshot() {
    int mib[] = {CTL_KERN, KERN_PROC, KERN_PROC_PROC, 0};
    size_t size = 0;
    if (sysctl(mib, 4, nullptr, &size, nullptr, 0) != 0 || size == 0)
      return;
    size += size / 4 + 0x4000;
    data_ = std::malloc(size);
    if (data_ == nullptr)
      return;
    size_ = size;
    if (sysctl(mib, 4, data_, &size_, nullptr, 0) != 0) {
      std::free(data_);
      data_ = nullptr;
      size_ = 0;
    }
  }

  ~ProcessSnapshot() { std::free(data_); }

  ProcessSnapshot(const ProcessSnapshot &) = delete;
  ProcessSnapshot &operator=(const ProcessSnapshot &) = delete;

  bool is_valid() const { return data_ != nullptr; }
  char *data() const { return static_cast<char *>(data_); }
  size_t size() const { return size_; }

 private:
  void *data_ = nullptr;
  size_t size_ = 0;
};

template <typename Visitor>
void for_each_process(Visitor &&visitor) {
  ProcessSnapshot snapshot;
  if (!snapshot.is_valid())
    return;

  char *cursor = snapshot.data();
  char *const end = cursor + snapshot.size();
  while (cursor < end) {
    const size_t remaining = static_cast<size_t>(end - cursor);
    if (remaining < sizeof(int))
      break;
    const auto *process = reinterpret_cast<const struct kinfo_proc *>(cursor);
    const int struct_size = process->ki_structsize;
    if (struct_size <= 0 ||
        static_cast<size_t>(struct_size) < sizeof(struct kinfo_proc) ||
        static_cast<size_t>(struct_size) > remaining)
      break;
    if (visitor(*process))
      return;
    cursor += struct_size;
  }
}

uint64_t process_generation(const struct kinfo_proc &process) {
  return (static_cast<uint64_t>(process.ki_start.tv_sec) << 32) |
         static_cast<uint32_t>(process.ki_start.tv_usec);
}

bool name_matches(const char *candidate, const char *query, bool substring) {
  return substring ? std::strstr(candidate, query) != nullptr
                   : std::strcmp(candidate, query) == 0;
}

template <size_t N>
bool read_process_name(const struct kinfo_proc &process, char (&name)[N]) {
  std::memset(name, 0, N);
  if (get_process_name_hook != nullptr) {
    if (get_process_name_hook(process.ki_pid, name) != 0)
      return false;
    name[N - 1] = '\0';
    return true;
  }
  std::strncpy(name, process.ki_comm, N - 1);
  return true;
}

bool read_app_id(pid_t pid, int32_t &app_id) {
  char app_info[kAppInfoBufferSize] = {};
  if (get_app_info_hook == nullptr || get_app_info_hook(pid, app_info) != 0)
    return false;
  std::memcpy(&app_id, app_info, sizeof(app_id));
  return true;
}

int score_process_name(const struct kinfo_proc &process,
                       const char *process_name) {
  const size_t comm_length =
      ::strnlen(process.ki_comm, sizeof(process.ki_comm));
  if (comm_length > 0 && std::strcmp(process.ki_comm, process_name) == 0)
    return 4;
  if (comm_length > 0 &&
      std::strncmp(process.ki_comm, process_name, comm_length) == 0)
    return 3;
  if (process.ki_tdname[0] != '\0' &&
      std::strcmp(process.ki_tdname, process_name) == 0)
    return 2;
  return 1;
}

pid_t scan_kinfo(const char *name, bool substring) {
  if (name == nullptr || name[0] == '\0')
    return -1;

  pid_t found = -1;
  for_each_process([&](const struct kinfo_proc &process) {
    if (name_matches(process.ki_comm, name, substring) ||
        (process.ki_tdname[0] != '\0' &&
         name_matches(process.ki_tdname, name, substring))) {
      found = process.ki_pid;
      return true;
    }
    return false;
  });
  return found;
}

}

extern "C" void aniketos_proc_set_sce_hooks(aniketos_get_process_name_fn get_name,
                                         aniketos_get_app_info_fn get_app_info,
                                         aniketos_get_bigapp_id_fn get_bigapp) {
  get_process_name_hook = get_name;
  get_app_info_hook = get_app_info;
  get_bigapp_id_hook = get_bigapp;
}

extern "C" int aniketos_resolve_running_bigapp(aniketos_bigapp_process_t *out) {
  if (out == nullptr)
    return -1;

  std::memset(out, 0, sizeof(*out));
  out->pid = -1;
  if (get_bigapp_id_hook == nullptr || get_app_info_hook == nullptr)
    return -1;

  const int bigapp_id = get_bigapp_id_hook();
  if (bigapp_id < 0)
    return -1;

  int best_score = -1;
  bool ambiguous = false;
  for_each_process([&](const struct kinfo_proc &process) {
    int32_t app_id = 0;
    if (!read_app_id(process.ki_pid, app_id) || app_id != bigapp_id)
      return false;

    char process_name[ANIKETOS_PROC_PROCESS_NAME_LEN];
    if (!read_process_name(process, process_name))
      return false;

    const int score = score_process_name(process, process_name);
    if (score > best_score) {
      best_score = score;
      ambiguous = false;
      out->pid = process.ki_pid;
      out->appid = app_id;
      std::strncpy(out->process_name, process_name,
                   sizeof(out->process_name) - 1);
      out->process_name[sizeof(out->process_name) - 1] = '\0';
      out->session_generation = process_generation(process);
    } else if (score == best_score) {
      ambiguous = true;
    }
    return false;
  });

  if (best_score < 0)
    return -1;
  return ambiguous ? -2 : 0;
}

extern "C" pid_t aniketos_find_pid(const char *name) {
  return scan_kinfo(name, false);
}

extern "C" pid_t find_pid(const char *name) {
  return aniketos_find_pid(name);
}

extern "C" pid_t aniketos_find_pid_substr(const char *substr) {
  return scan_kinfo(substr, true);
}

extern "C" bool aniketos_proc_is_alive(pid_t pid) {
  if (pid <= 0)
    return false;
  int mib[] = {CTL_KERN, KERN_PROC, KERN_PROC_PID, static_cast<int>(pid)};
  return sysctl(mib, 4, nullptr, nullptr, nullptr, 0) == 0;
}

extern "C" pid_t aniketos_find_pid_ex(const char *name, bool needle,
                                      bool for_bigapp) {
  if (name == nullptr)
    return -1;

  if (!for_bigapp || get_bigapp_id_hook == nullptr ||
      get_app_info_hook == nullptr)
    return needle ? aniketos_find_pid_substr(name) : aniketos_find_pid(name);

  const int bigapp_id = get_bigapp_id_hook();
  if (bigapp_id < 0)
    return -1;

  pid_t found = -1;
  for_each_process([&](const struct kinfo_proc &process) {
    int32_t app_id = 0;
    if (!read_app_id(process.ki_pid, app_id) || app_id != bigapp_id)
      return false;

    char process_name[ANIKETOS_PROC_PROCESS_NAME_LEN];
    if (!read_process_name(process, process_name))
      return false;

    if (name[0] == '\0' ||
        (needle ? std::strstr(process_name, name) != nullptr
                : std::strcmp(process_name, name) == 0)) {
      found = process.ki_pid;
      return true;
    }
    return false;
  });
  return found;
}
