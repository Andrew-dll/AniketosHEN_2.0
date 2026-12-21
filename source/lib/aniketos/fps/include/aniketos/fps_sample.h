/* Copyright (C) 2026 OnionHEN / LightningMods */
#pragma once

#include <aniketos/system_tmp.h>

#include <fcntl.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#ifdef __cplusplus
extern "C" {
#endif

#define ANIKETOS_FPS_MAGIC 0x4F465053u
#define ANIKETOS_FPS_SAMPLE_BYTES 128
#define ANIKETOS_FPS_STALE_NS 2000000000ull

enum AniketosFpsSource {
  ANIKETOS_FPS_SRC_NONE = 0,
  ANIKETOS_FPS_SRC_SCANOUT = 1u << 0,
  ANIKETOS_FPS_SRC_RING = 1u << 1,
  ANIKETOS_FPS_SRC_GLOBAL = 1u << 2,
  ANIKETOS_FPS_SRC_HYBRID = 1u << 3,
  ANIKETOS_FPS_SRC_MULTIPASS = 1u << 4,
  ANIKETOS_FPS_SRC_BC = 1u << 5
};

struct AniketosFpsSample {
  uint32_t magic;
  uint32_t seq;
  int32_t pid;
  uint8_t valid;
  uint8_t source;
  uint8_t pad[2];
  float fps;
  uint32_t pad_align;
  uint64_t unix_ns;
  char title_id[16];
  uint8_t reserved[80];
};

static inline uint64_t aniketos_fps_realtime_ns(void) {
  struct timespec ts;
  if (clock_gettime(CLOCK_REALTIME, &ts) != 0)
    return 0;
  return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

static inline int aniketos_fps_seqlock_load(
    const volatile struct AniketosFpsSample *src,
    struct AniketosFpsSample *dst) {
  if (!src || !dst)
    return -1;
  for (int i = 0; i < 8; ++i) {
    const uint32_t s1 = __atomic_load_n(&src->seq, __ATOMIC_ACQUIRE);
    if (s1 & 1u)
      continue;
    memcpy(dst, (const void *)src, sizeof(*dst));
    __atomic_thread_fence(__ATOMIC_ACQUIRE);
    const uint32_t s2 = __atomic_load_n(&src->seq, __ATOMIC_RELAXED);
    if (s1 == s2)
      return 0;
  }
  return -1;
}

static inline struct AniketosFpsSample *aniketos_fps_map_ro(void) {
  const int fd = open(ANIKETOS_SYSTEM_TMP_FPS_SAMPLE, O_RDONLY);
  if (fd < 0)
    return (struct AniketosFpsSample *)MAP_FAILED;
  struct stat st;
  if (fstat(fd, &st) != 0 || st.st_size < ANIKETOS_FPS_SAMPLE_BYTES) {
    close(fd);
    return (struct AniketosFpsSample *)MAP_FAILED;
  }
  void *p = mmap(NULL, ANIKETOS_FPS_SAMPLE_BYTES, PROT_READ, MAP_SHARED, fd, 0);
  close(fd);
  return (struct AniketosFpsSample *)p;
}

static inline int aniketos_fps_read(struct AniketosFpsSample *out) {
  static struct AniketosFpsSample *map;
  if (!out)
    return -1;
  memset(out, 0, sizeof(*out));
  if (!map) {
    map = aniketos_fps_map_ro();
    if (map == (struct AniketosFpsSample *)MAP_FAILED) {
      map = NULL;
      return -1;
    }
  }
  struct AniketosFpsSample local;
  if (aniketos_fps_seqlock_load(map, &local) != 0)
    return -1;
  if (local.magic != ANIKETOS_FPS_MAGIC || !local.valid)
    return -1;
  const uint64_t now = aniketos_fps_realtime_ns();
  if (local.unix_ns == 0 || now < local.unix_ns ||
      now - local.unix_ns > ANIKETOS_FPS_STALE_NS)
    return -1;
  *out = local;
  return 0;
}

#ifdef __cplusplus
}
#endif

#ifdef __cplusplus
static_assert(sizeof(AniketosFpsSample) == ANIKETOS_FPS_SAMPLE_BYTES,
              "AniketosFpsSample must stay 128 bytes");
static_assert(offsetof(AniketosFpsSample, unix_ns) == 24,
              "unix_ns must be 8-byte aligned");
#endif
