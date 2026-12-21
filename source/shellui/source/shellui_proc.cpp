/* Copyright (C) 2025 OnionHEN / LightningMods */

#include "hooked_funcs.hpp"
#include <aniketos/proc_query.h>
#include "ipc.hpp"
#include "external_symbols.hpp"
#include <cerrno>
#include <cstdint>
#include <fcntl.h>
#include <string>
#include <sys/types.h>
#include <unistd.h>

extern "C" {
int sceShellCoreUtilIsUsbMassStorageMounted(int num);
}

int usbpath()
{
  for (int index = 0; index < 8; ++index) {
    if (sceShellCoreUtilIsUsbMassStorageMounted(
            static_cast<unsigned int>(index)) != 0)
      return index;
  }
  return -1;
}

bool write_asset(const char *path, const void *start, uint32_t size)
{
  const int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0777);
  if (fd < 0)
    return false;

  const char *cursor = static_cast<const char *>(start);
  uint32_t remaining = size;
  bool ok = true;
  while (remaining > 0) {
    const ssize_t written = write(fd, cursor, remaining);
    if (written < 0) {
      if (errno == EINTR)
        continue;
      ok = false;
      break;
    }
    if (written == 0) {
      ok = false;
      break;
    }
    cursor += written;
    remaining -= static_cast<uint32_t>(written);
  }
  if (close(fd) != 0)
    ok = false;
  return ok;
}

std::string remove_ps5_suffix(const std::string &filename)
{
  const std::size_t position = filename.find("-ps5");
  if (position == std::string::npos)
    return filename;
  return filename.substr(0, position) + filename.substr(position + 4);
}

int sceSystemServiceGetAppId(const char *tid)
{
  const pid_t pid = aniketos_find_pid_ex(tid, false, false);
  if (pid < 0)
    return aniketos_find_pid_ex(remove_ps5_suffix(tid).c_str(), false, false);
  return pid;
}

void KillAllWithName(const char *name, int)
{
  IPC_Client &ipc = IPC_Client::getInstance(false);
  for (pid_t pid = -1; (pid = aniketos_find_pid_ex(name, true, false)) > 0;)
    ipc.ForceKillPID(pid);
}

bool Get_Running_App_TID(std::string &title_id, int &BigAppid)
{
  BigAppid = sceSystemServiceGetAppIdOfRunningBigApp();
  if (BigAppid < 0)
    return false;

  char tid[255] = {};
  if (sceSystemServiceGetAppTitleId(BigAppid, tid) != 0)
    return false;

  title_id = tid;
  return true;
}
