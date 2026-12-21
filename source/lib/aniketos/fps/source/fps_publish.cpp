/* Copyright (C) 2026 OnionHEN / LightningMods */
#include <aniketos/fps_publish.hpp>

#include <cstring>
#include <fcntl.h>
#include <sys/mman.h>
#include <unistd.h>

namespace aniketos {
namespace fps {
namespace {

AniketosFpsSample *g_map = nullptr;

}

bool publish_open() {
  if (g_map)
    return true;

  const int fd = open(ANIKETOS_SYSTEM_TMP_FPS_SAMPLE, O_RDWR | O_CREAT, 0644);
  if (fd < 0)
    return false;
  if (ftruncate(fd, ANIKETOS_FPS_SAMPLE_BYTES) != 0) {
    close(fd);
    return false;
  }
  void *mapping = mmap(nullptr, ANIKETOS_FPS_SAMPLE_BYTES,
                       PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
  close(fd);
  if (mapping == MAP_FAILED)
    return false;
  g_map = static_cast<AniketosFpsSample *>(mapping);
  std::memset(g_map, 0, sizeof(*g_map));
  g_map->magic = ANIKETOS_FPS_MAGIC;
  g_map->pid = -1;
  return true;
}

void publish_close() {
  if (g_map)
    munmap(g_map, ANIKETOS_FPS_SAMPLE_BYTES);
  g_map = nullptr;
}

void publish(const AniketosFpsSample &sample) {
  if (!publish_open())
    return;
  const uint32_t seq = __atomic_load_n(&g_map->seq, __ATOMIC_RELAXED);
  __atomic_store_n(&g_map->seq, seq + 1u, __ATOMIC_RELAXED);
  __atomic_thread_fence(__ATOMIC_RELEASE);
  AniketosFpsSample tmp = sample;
  tmp.magic = ANIKETOS_FPS_MAGIC;
  tmp.seq = seq + 1u;
  std::memcpy(static_cast<void *>(g_map), &tmp, sizeof(tmp));
  __atomic_store_n(&g_map->seq, seq + 2u, __ATOMIC_RELEASE);
}

}
}
