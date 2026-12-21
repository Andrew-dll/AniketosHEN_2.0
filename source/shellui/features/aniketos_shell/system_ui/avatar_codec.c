#include "aniketos_shell/system_ui/avatar_codec.h"

#include <aniketos/fs.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_GIF
#define STBI_NO_HDR
#define STBI_NO_LINEAR
#define STBI_NO_STDIO
#define STBI_NO_SIMD
#include "stb_image.h"

#define STB_IMAGE_RESIZE_IMPLEMENTATION
#define STBIR_NO_SIMD
#include "stb_image_resize2.h"

#define MSF_GIF_IMPL
#define MSF_GIF_NO_SSE2
#include "msf_gif.h"

enum {
  AVATAR_CODEC_MAX_INPUT = 8 * 1024 * 1024,
  AVATAR_CODEC_MAX_FRAMES = 120,
  AVATAR_CODEC_MAX_BYTES = 2 * 1024 * 1024,
  AVATAR_CODEC_MAX_DIMENSION = 4096,
  AVATAR_CODEC_MAX_PIXELS = 16 * 1024 * 1024,
  AVATAR_CODEC_KEPT_SIDE = 256,
  AVATAR_CODEC_PATH_SIZE = 4096
};

typedef struct {
  unsigned char *pixels[AVATAR_CODEC_MAX_FRAMES];
  int delays_ms[AVATAR_CODEC_MAX_FRAMES];
  int count;
} KeptFrames;

static void set_error(char *error, unsigned long error_size,
                      const char *message) {
  if (!error || error_size == 0)
    return;
  (void)snprintf(error, (size_t)error_size, "%s", message);
}

static int read_whole_file(const char *path, unsigned char **out_data,
                           size_t *out_size) {
  FILE *file = fopen(path, "rb");
  if (!file)
    return -1;
  long length = 0;
  if (fseek(file, 0, SEEK_END) == 0)
    length = ftell(file);
  unsigned char *data = NULL;
  if (length > 0 && length <= AVATAR_CODEC_MAX_INPUT &&
      fseek(file, 0, SEEK_SET) == 0)
    data = (unsigned char *)malloc((size_t)length);
  if (data && fread(data, 1, (size_t)length, file) != (size_t)length) {
    free(data);
    data = NULL;
  }
  fclose(file);
  if (!data)
    return -1;
  *out_data = data;
  *out_size = (size_t)length;
  return 0;
}

static int stat_regular_file(const char *path, long long *size,
                             long long *mtime) {
  struct stat info;
  if (stat(path, &info) != 0 || !S_ISREG(info.st_mode))
    return -1;
  if (size)
    *size = (long long)info.st_size;
  if (mtime)
    *mtime = (long long)info.st_mtime;
  return 0;
}

static int build_meta_path(const char *cache, char *path) {
  const int written =
      snprintf(path, AVATAR_CODEC_PATH_SIZE, "%s.meta", cache);
  return written >= 0 && written < AVATAR_CODEC_PATH_SIZE;
}

static int meta_matches_source(const char *cache, long long source_size,
                               long long source_mtime) {
  char meta_path[AVATAR_CODEC_PATH_SIZE];
  char tag[32];
  long long size = 0;
  long long mtime = 0;
  if (!build_meta_path(cache, meta_path))
    return 0;
  FILE *file = fopen(meta_path, "r");
  if (!file)
    return 0;
  const int fields = fscanf(file, "%31s %lld %lld", tag, &size, &mtime);
  fclose(file);
  return fields == 3 && strcmp(tag, "aniketos-avatar") == 0 &&
         size == source_size && mtime == source_mtime;
}

int avatar_codec_should_fit(const char *path) {
  unsigned char header[10];
  long long size = 0;
  if (!path || stat_regular_file(path, &size, NULL) != 0)
    return 0;
  FILE *file = fopen(path, "rb");
  if (!file)
    return 0;
  const size_t got = fread(header, 1, sizeof(header), file);
  fclose(file);
  if (got < sizeof(header))
    return 0;
  if (memcmp(header, "GIF87a", 6) != 0 && memcmp(header, "GIF89a", 6) != 0)
    return 0;
  const unsigned width = (unsigned)header[6] | ((unsigned)header[7] << 8);
  const unsigned height = (unsigned)header[8] | ((unsigned)header[9] << 8);
  if (width > 256 || height > 256)
    return 1;
  return size > 140000;
}

int avatar_codec_cache_valid(const char *source, const char *cache) {
  long long cache_size = 0;
  long long source_size = 0;
  long long source_mtime = 0;
  if (!source || !cache)
    return 0;
  if (stat_regular_file(cache, &cache_size, NULL) != 0 || cache_size <= 0)
    return 0;
  if (stat_regular_file(source, &source_size, &source_mtime) != 0)
    return 0;
  return meta_matches_source(cache, source_size, source_mtime);
}

static void fold_frames(KeptFrames *kept) {
  for (int i = 0; i < AVATAR_CODEC_MAX_FRAMES / 2; ++i) {
    free(kept->pixels[2 * i + 1]);
    kept->pixels[i] = kept->pixels[2 * i];
    kept->delays_ms[i] = kept->delays_ms[2 * i] + kept->delays_ms[2 * i + 1];
  }
  kept->count = AVATAR_CODEC_MAX_FRAMES / 2;
}

static unsigned char *resize_frame(const unsigned char *canvas,
                                   const stbi__gif *gif) {
  const int side = gif->w < gif->h ? gif->w : gif->h;
  const int x = (gif->w - side) / 2;
  const int y = (gif->h - side) / 2;
  const size_t corner = ((size_t)y * (size_t)gif->w + (size_t)x) * 4u;
  unsigned char *pixels = (unsigned char *)malloc(
      (size_t)AVATAR_CODEC_KEPT_SIDE * AVATAR_CODEC_KEPT_SIDE * 4u);
  if (!pixels)
    return NULL;
  if (!stbir_resize_uint8_srgb(canvas + corner, side, side, gif->w * 4,
                               pixels, AVATAR_CODEC_KEPT_SIDE,
                               AVATAR_CODEC_KEPT_SIDE, 0, STBIR_RGBA)) {
    free(pixels);
    return NULL;
  }
  return pixels;
}

static int decode_frames(const unsigned char *data, size_t size,
                         KeptFrames *kept) {
  stbi__context context;
  stbi__gif *gif = (stbi__gif *)calloc(1, sizeof(stbi__gif));
  int channels = 4;
  int step = 1;
  int ok = gif != NULL;
  stbi__start_mem(&context, data, (int)size);
  for (int frame = 0; ok; ++frame) {
    unsigned char *canvas =
        stbi__gif_load_next(&context, gif, &channels, 4, gif->background);
    if (!canvas || canvas == (unsigned char *)&context)
      break;
    if (frame / step == AVATAR_CODEC_MAX_FRAMES) {
      fold_frames(kept);
      step *= 2;
    }
    if (frame % step == 0) {
      unsigned char *pixels = resize_frame(canvas, gif);
      if (!pixels) {
        ok = 0;
        break;
      }
      kept->pixels[kept->count] = pixels;
      kept->delays_ms[kept->count++] = 0;
    }
    int *delay = &kept->delays_ms[kept->count - 1];
    if (*delay < 655350)
      *delay += gif->delay;
    usleep(1000);
  }
  if (gif) {
    STBI_FREE(gif->out);
    STBI_FREE(gif->history);
    STBI_FREE(gif->background);
  }
  free(gif);
  for (int i = 0; i < kept->count; ++i) {
    const int centiseconds = kept->delays_ms[i] / 10;
    kept->delays_ms[i] = centiseconds < 2       ? 2
                         : centiseconds > 65535 ? 65535
                                                : centiseconds;
  }
  return ok && kept->count > 0;
}

static MsfGifResult encode_at_size(const KeptFrames *kept, int target) {
  unsigned char *resized =
      (unsigned char *)malloc((size_t)target * (size_t)target * 4u);
  if (!resized)
    return (MsfGifResult){0};
  MsfGifState state = {0};
  if (!msf_gif_begin(&state, target, target)) {
    free(resized);
    return (MsfGifResult){0};
  }
  msf_gif_alpha_threshold = 128;
  int ok = 1;
  for (int i = 0; ok && i < kept->count; ++i) {
    ok = stbir_resize_uint8_srgb(
             kept->pixels[i], AVATAR_CODEC_KEPT_SIDE,
             AVATAR_CODEC_KEPT_SIDE, 0, resized, target, target, 0,
             STBIR_RGBA) != 0 &&
         msf_gif_frame(&state, resized, kept->delays_ms[i], 8, 0) != 0;
    usleep(1000);
  }
  free(resized);
  MsfGifResult result = msf_gif_end(&state);
  if (!ok || !result.data || result.dataSize == 0) {
    msf_gif_free(result);
    return (MsfGifResult){0};
  }
  return result;
}

static MsfGifResult encode_within_limit(const KeptFrames *kept) {
  static const int kTargets[] = {AVATAR_CODEC_KEPT_SIDE, 192, 128};
  for (size_t i = 0; i < sizeof(kTargets) / sizeof(kTargets[0]); ++i) {
    MsfGifResult encoded = encode_at_size(kept, kTargets[i]);
    if (encoded.data && encoded.dataSize <= AVATAR_CODEC_MAX_BYTES)
      return encoded;
    msf_gif_free(encoded);
  }
  return (MsfGifResult){0};
}

static bool save_file(const char *path, const void *data, size_t size) {
  if (!write_file_atomic(path, data, size))
    return false;
  chmod(path, 0644);
  return true;
}

static int write_meta(const char *cache, long long source_size,
                      long long source_mtime) {
  char meta_path[AVATAR_CODEC_PATH_SIZE];
  char text[96];
  if (!build_meta_path(cache, meta_path))
    return -1;
  const int length = snprintf(text, sizeof(text), "aniketos-avatar %lld %lld\n",
                              source_size, source_mtime);
  if (length <= 0 || (size_t)length >= sizeof(text))
    return -1;
  return save_file(meta_path, text, (size_t)length) ? 0 : -1;
}

int avatar_codec_fit(const char *source, const char *cache, char *error,
                     unsigned long error_size) {
  if (!source || !cache) {
    set_error(error, error_size, "invalid arguments");
    return -1;
  }
  long long source_size = 0;
  long long source_mtime = 0;
  if (stat_regular_file(source, &source_size, &source_mtime) != 0) {
    set_error(error, error_size, "read failed");
    return -1;
  }
  unsigned char *data = NULL;
  size_t data_size = 0;
  if (read_whole_file(source, &data, &data_size) != 0) {
    set_error(error, error_size, "read failed");
    return -1;
  }
  int width = 0;
  int height = 0;
  int components = 0;
  if (!stbi_info_from_memory(data, (int)data_size, &width, &height,
                             &components) ||
      width <= 0 || height <= 0 || width > AVATAR_CODEC_MAX_DIMENSION ||
      height > AVATAR_CODEC_MAX_DIMENSION ||
      (long long)width * (long long)height > AVATAR_CODEC_MAX_PIXELS) {
    free(data);
    set_error(error, error_size, "dimensions rejected");
    return -1;
  }
  if (!avatar_codec_decode_fits(data, data_size)) {
    free(data);
    set_error(error, error_size, "too big to decode");
    return -1;
  }
  KeptFrames kept = {0};
  const int decoded = decode_frames(data, data_size, &kept);
  free(data);
  MsfGifResult encoded = {0};
  if (decoded)
    encoded = encode_within_limit(&kept);
  int result = -1;
  if (!decoded)
    set_error(error, error_size, "decode failed");
  else if (!encoded.data)
    set_error(error, error_size, "output too large");
  else if (!save_file(cache, encoded.data, encoded.dataSize))
    set_error(error, error_size, "write failed");
  else if (write_meta(cache, source_size, source_mtime) != 0) {
    remove(cache);
    set_error(error, error_size, "meta failed");
  } else
    result = 0;
  msf_gif_free(encoded);
  for (int i = 0; i < kept.count; ++i)
    free(kept.pixels[i]);
  return result;
}
