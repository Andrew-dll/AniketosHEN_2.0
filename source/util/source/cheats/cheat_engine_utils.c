#include "cheats/cheat_engine_internal.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "util_platform.h"

int aniketos_cheat_hex_decode(const char *hex, uint8_t *out, size_t max_len,
                              size_t *out_len) {
  size_t len;
  size_t i = 0;
  size_t j = 0;
  char tmp[3] = {0, 0, 0};

  if (hex == NULL || out_len == NULL || (max_len > 0 && out == NULL)) {
    return -1;
  }
  len = strlen(hex);
  if ((len % 2) != 0) {
    if (max_len == 0 || !isxdigit((unsigned char)hex[0])) {
      return -1;
    }
    tmp[0] = '0';
    tmp[1] = hex[i++];
    out[j++] = (uint8_t)strtoul(tmp, NULL, 16);
  }

  while (i < len && j < max_len) {
    tmp[0] = hex[i++];
    tmp[1] = hex[i++];
    if (!isxdigit((unsigned char)tmp[0]) ||
        !isxdigit((unsigned char)tmp[1])) {
      return -1;
    }
    out[j++] = (uint8_t)strtoul(tmp, NULL, 16);
  }

  *out_len = j;
  return i == len ? 0 : -1;
}

char *aniketos_cheat_load_file_buffer(const char *path, long *size_out) {
  char *buf = NULL;
  size_t buf_size = 0;

  if (util_file_read_alloc(path, &buf, &buf_size, (size_t)-1) < 0) {
    return NULL;
  }
  if (size_out != NULL) {
    *size_out = (long)buf_size;
  }
  return buf;
}

void aniketos_cheat_replace_all(char *text, size_t cap, const char *from,
                                const char *to) {
  size_t tmp_cap;
  size_t from_len;
  size_t to_len;
  const char *src;
  char *dst;

  if (text == NULL || from == NULL || to == NULL || cap == 0) {
    return;
  }
  from_len = strlen(from);
  to_len = strlen(to);
  if (from_len == 0) {
    return;
  }

  tmp_cap = cap;
  char *tmp = (char *)calloc(tmp_cap, 1);
  if (tmp == NULL) {
    return;
  }
  src = text;
  dst = tmp;

  while (*src != '\0' && (size_t)(dst - tmp) + 1 < tmp_cap) {
    if (strncmp(src, from, from_len) == 0) {
      if ((size_t)(dst - tmp) + to_len + 1 > tmp_cap) {
        break;
      }
      memcpy(dst, to, to_len);
      dst += to_len;
      src += from_len;
    } else {
      *dst++ = *src++;
    }
  }
  *dst = '\0';
  snprintf(text, cap, "%s", tmp);
  aniketos_cheat_secure_zero(tmp, tmp_cap);
  free(tmp);
}

void aniketos_cheat_xml_unescape(char *text) {
  static const struct {
    const char *entity;
    size_t len;
    char ch;
  } kEntities[] = {
      {"&quot;", 6, '"'}, {"&apos;", 6, '\''}, {"&amp;", 5, '&'},
      {"&lt;", 4, '<'},   {"&gt;", 4, '>'},
  };
  char *src;
  char *dst;

  if (text == NULL) {
    return;
  }
  src = text;
  dst = text;
  while (*src != '\0') {
    if (*src == '&') {
      size_t i;
      for (i = 0; i < sizeof(kEntities) / sizeof(kEntities[0]); ++i) {
        if (strncmp(src, kEntities[i].entity, kEntities[i].len) == 0) {
          *dst++ = kEntities[i].ch;
          src += kEntities[i].len;
          break;
        }
      }
      if (i < sizeof(kEntities) / sizeof(kEntities[0])) {
        continue;
      }
    }
    *dst++ = *src++;
  }
  *dst = '\0';
}

void aniketos_cheat_secure_zero(void *ptr, size_t len) {
  volatile unsigned char *p = (volatile unsigned char *)ptr;

  if (p == NULL) {
    return;
  }
  while (len-- > 0) {
    *p++ = 0;
  }
}

void aniketos_cheat_file_clear(aniketos_cheat_file_t *f) {
  if (f == NULL) {
    return;
  }
  if (f->cheats != NULL) {
    for (size_t i = 0; i < f->cheat_count; i++) {
      if (f->cheats[i].patches != NULL) {
        aniketos_cheat_secure_zero(
            f->cheats[i].patches,
            f->cheats[i].patch_capacity * sizeof(aniketos_patch_t));
      }
      free(f->cheats[i].patches);
    }
    aniketos_cheat_secure_zero(
        f->cheats, f->cheat_capacity * sizeof(aniketos_cheat_entry_t));
  }
  free(f->cheats);
  memset(f, 0, sizeof(*f));
  f->master_code_id = -1;
}

int aniketos_cheat_file_add_author(aniketos_cheat_file_t *f, const char *author) {
  size_t i = 0;

  if (f == NULL || author == NULL || author[0] == '\0') {
    return -1;
  }
  for (i = 0; i < f->author_count; ++i) {
    if (strncmp(f->authors[i], author, ANIKETOS_AUTHOR_NAME_LEN - 1) == 0) {
      return 0;
    }
  }
  if (f->author_count >= ANIKETOS_MAX_AUTHORS) {
    return -1;
  }
  snprintf(f->authors[f->author_count], ANIKETOS_AUTHOR_NAME_LEN, "%s", author);
  ++f->author_count;
  return 0;
}

int aniketos_cheat_file_ensure_cheat(aniketos_cheat_file_t *f) {
  size_t new_cap;
  aniketos_cheat_entry_t *new_arr;

  if (f == NULL) {
    return -1;
  }
  if (f->cheat_count < f->cheat_capacity) {
    return 0;
  }
  new_cap = f->cheat_capacity == 0 ? 4 : f->cheat_capacity * 2;
  new_arr = (aniketos_cheat_entry_t *)realloc(
      f->cheats, new_cap * sizeof(aniketos_cheat_entry_t));
  if (new_arr == NULL) {
    return -1;
  }
  memset(&new_arr[f->cheat_capacity], 0,
         (new_cap - f->cheat_capacity) * sizeof(aniketos_cheat_entry_t));
  f->cheats = new_arr;
  f->cheat_capacity = new_cap;
  return 0;
}

int aniketos_cheat_entry_ensure_patch(aniketos_cheat_entry_t *e) {
  size_t new_cap;
  aniketos_patch_t *new_arr;

  if (e == NULL) {
    return -1;
  }
  if (e->patch_count < e->patch_capacity) {
    return 0;
  }
  new_cap = e->patch_capacity == 0 ? 4 : e->patch_capacity * 2;
  new_arr = (aniketos_patch_t *)realloc(e->patches,
                                        new_cap * sizeof(aniketos_patch_t));
  if (new_arr == NULL) {
    return -1;
  }
  memset(&new_arr[e->patch_capacity], 0,
         (new_cap - e->patch_capacity) * sizeof(aniketos_patch_t));
  e->patches = new_arr;
  e->patch_capacity = new_cap;
  return 0;
}
