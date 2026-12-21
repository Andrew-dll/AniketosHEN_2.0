#include "cheats/cheat_engine_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.hpp"
#include "keystone/keystone.h"
#include "mc4/aes.h"
#include "mc4/base64.h"
#include "miniz.h"
#include "sha256.h"

static const uint8_t SHNEXT_FIELD[64] = {
    0x04, 0x14, 0x02, 0x80, 0x01, 0x20, 0xF3, 0xEB,
    0x03, 0x01, 0x02, 0x80, 0x00, 0x20, 0xF3, 0xEB,
    0x05, 0x18, 0x02, 0x80, 0x00, 0x20, 0xF3, 0xEB,
    0x00, 0x1C, 0x02, 0x80, 0x71, 0x0F, 0x8C, 0xBF,
    0xF2, 0x0E, 0x06, 0x08, 0x03, 0x06, 0x10, 0x10,
    0x00, 0x07, 0x24, 0xC8, 0x08, 0x05, 0x0E, 0x3E,
    0x00, 0x04, 0x20, 0xC8, 0x01, 0x07, 0x25, 0xC8,
    0x00, 0x05, 0x28, 0xC8, 0x00, 0x06, 0x2C, 0xC8,
};

static const char SHNEXT_PROCESS_KEY[] = "#my*S3cr3t";

static int shnext_deflate_decompress(const uint8_t *data, size_t data_len,
                                     uint8_t **out, size_t *out_len) {
  size_t buf_len;

  *out = NULL;
  *out_len = 0;
  if (data_len > (SIZE_MAX - 1024) / 10) {
    return -1;
  }
  buf_len = data_len * 10 + 1024;

  for (int attempt = 0; attempt < 4; ++attempt) {
    uint8_t *buf = (uint8_t *)malloc(buf_len);
    if (buf == NULL) {
      return -1;
    }
    size_t result = tinfl_decompress_mem_to_mem(
        buf, buf_len, data, data_len,
        TINFL_FLAG_USING_NON_WRAPPING_OUTPUT_BUF);
    if (result > 0 && result <= buf_len) {
      *out = buf;
      *out_len = result;
      return 0;
    }
    aniketos_cheat_secure_zero(buf, buf_len);
    free(buf);
    if (attempt == 3 || buf_len > SIZE_MAX / 2) {
      break;
    }
    buf_len *= 2;
  }

  return -1;
}

static void shnext_clear_json_strings(cJSON *item) {
  if (item == NULL) {
    return;
  }
  if (item->valuestring != NULL) {
    aniketos_cheat_secure_zero(item->valuestring, strlen(item->valuestring));
  }
  shnext_clear_json_strings(item->child);
  shnext_clear_json_strings(item->next);
}

static void shnext_sha256(const uint8_t *data, size_t data_len,
                          uint8_t hash[32]) {
  SHA256_CTX ctx;

  sha256_init(&ctx);
  sha256_update(&ctx, data, data_len);
  sha256_final(&ctx, hash);
  aniketos_cheat_secure_zero(&ctx, sizeof(ctx));
}

static size_t shnext_pkcs7_unpad(uint8_t *buf, size_t len) {
  uint8_t pad;

  if (len == 0) {
    return 0;
  }
  pad = buf[len - 1];
  if (pad == 0 || pad > AES_BLOCKLEN) {
    return len;
  }
  for (size_t i = len - pad; i < len; ++i) {
    if (buf[i] != pad) {
      return len;
    }
  }
  return len - pad;
}

static int shnext_aes256_cbc_decrypt(const uint8_t *ciphertext, size_t ct_len,
                                     const uint8_t key[32],
                                     const uint8_t iv[16], uint8_t **out,
                                     size_t *out_len) {
  struct AES_ctx ctx;
  size_t plain_len;

  *out = NULL;
  *out_len = 0;
  if (ct_len == 0 || (ct_len % AES_BLOCKLEN) != 0) {
    return -1;
  }

  uint8_t *buf = (uint8_t *)malloc(ct_len);
  if (buf == NULL) {
    return -1;
  }
  memcpy(buf, ciphertext, ct_len);

  AES_init_ctx_iv(&ctx, key, iv);
  AES_CBC_decrypt_buffer(&ctx, buf, ct_len);
  aniketos_cheat_secure_zero(&ctx, sizeof(ctx));

  plain_len = shnext_pkcs7_unpad(buf, ct_len);
  if (plain_len < ct_len) {
    aniketos_cheat_secure_zero(buf + plain_len, ct_len - plain_len);
  }
  *out = buf;
  *out_len = plain_len;
  return 0;
}

static char *shnext_decrypt_process_name(const char *b64_blob,
                                         size_t *size_out) {
  unsigned char *raw = NULL;
  size_t raw_len = 0;
  uint8_t proc_key[32];
  uint8_t *plain = NULL;
  size_t plain_len = 0;
  char *result = NULL;
  size_t result_size = 0;

  if (size_out != NULL) {
    *size_out = 0;
  }
  if (b64_blob == NULL) {
    return NULL;
  }
  raw = base64_decode((const unsigned char *)b64_blob, strlen(b64_blob),
                      &raw_len);
  if (raw == NULL || raw_len < 17) {
    if (raw != NULL) {
      aniketos_cheat_secure_zero(raw, raw_len);
    }
    free(raw);
    return NULL;
  }

  shnext_sha256((const uint8_t *)SHNEXT_PROCESS_KEY,
                strlen(SHNEXT_PROCESS_KEY), proc_key);

  if (shnext_aes256_cbc_decrypt(raw + 16, raw_len - 16, proc_key, raw, &plain,
                                &plain_len) < 0) {
    aniketos_cheat_secure_zero(raw, raw_len);
    aniketos_cheat_secure_zero(proc_key, sizeof(proc_key));
    free(raw);
    return NULL;
  }
  aniketos_cheat_secure_zero(raw, raw_len);
  free(raw);

  if (plain_len >= 23 && plain[17] == 0x06) {
    uint32_t str_len = ((uint32_t)plain[19] << 24) |
                       ((uint32_t)plain[20] << 16) |
                       ((uint32_t)plain[21] << 8) | (uint32_t)plain[22];
    if ((size_t)str_len <= plain_len - 23) {
      result = (char *)malloc((size_t)str_len + 1);
      if (result != NULL) {
        memcpy(result, plain + 23, str_len);
        result[str_len] = '\0';
        result_size = (size_t)str_len + 1;
      }
    }
  }

  if (result == NULL) {
    result = (char *)malloc(plain_len + 1);
    if (result != NULL) {
      memcpy(result, plain, plain_len);
      result[plain_len] = '\0';
      result_size = plain_len + 1;
    }
  }

  aniketos_cheat_secure_zero(plain, plain_len);
  aniketos_cheat_secure_zero(proc_key, sizeof(proc_key));
  free(plain);
  if (size_out != NULL) {
    *size_out = result_size;
  }
  return result;
}

static void shnext_get_entry_key_iv(int entry_index, uint8_t key[32],
                                    uint8_t iv[16]) {
  uint8_t key_byte = SHNEXT_FIELD[(entry_index * 5) % 64];
  uint8_t iv_byte = SHNEXT_FIELD[(entry_index * 5) % 32];

  memset(key, key_byte, 32);
  memset(iv, iv_byte, 16);
}

static int shnext_parse_nop(const char *value, uint8_t *out_bytes,
                            size_t *out_len) {
  char *end = NULL;
  long nop_count;

  if (value == NULL || strncmp(value, "nop:", 4) != 0) {
    return -1;
  }
  nop_count = strtol(value + 4, &end, 10);
  if (end == value + 4 || *end != '\0' || nop_count <= 0 ||
      nop_count > (long)ANIKETOS_MAX_PATCH_BYTES) {
    return -1;
  }
  memset(out_bytes, 0x90, (size_t)nop_count);
  *out_len = (size_t)nop_count;
  return 0;
}

static int shnext_assemble(const char *asm_text, uint8_t *out_bytes,
                           size_t *out_len) {
  ks_engine *ks = NULL;
  unsigned char *enc = NULL;
  size_t enc_size = 0;
  size_t count = 0;
  int rc;

  if (asm_text == NULL || asm_text[0] == '\0') {
    return -1;
  }

  if (ks_open(KS_ARCH_X86, KS_MODE_64, &ks) != KS_ERR_OK) {
    return -1;
  }

  rc = ks_asm(ks, asm_text, 0, &enc, &enc_size, &count);
  if (rc != 0) {
    if (enc != NULL) {
      aniketos_cheat_secure_zero(enc, enc_size);
      ks_free(enc);
    }
    ks_close(ks);
    return -1;
  }

  if (enc == NULL || enc_size == 0 ||
      enc_size > ANIKETOS_MAX_PATCH_BYTES) {
    if (enc != NULL) {
      aniketos_cheat_secure_zero(enc, enc_size);
      ks_free(enc);
    }
    ks_close(ks);
    return -1;
  }

  memcpy(out_bytes, enc, enc_size);
  *out_len = enc_size;

  aniketos_cheat_secure_zero(enc, enc_size);
  ks_free(enc);
  ks_close(ks);
  return 0;
}

static int shnext_asm_value_to_bytes(const char *value, uint8_t *out_bytes,
                                     size_t *out_len) {
  if (shnext_parse_nop(value, out_bytes, out_len) == 0) {
    return 0;
  }
  if (shnext_assemble(value, out_bytes, out_len) == 0) {
    return 0;
  }
  return -1;
}

static void shnext_parse_patch_value(const cJSON *var_obj, const char *key,
                                     uint8_t *out_bytes, size_t *out_len,
                                     bool *is_asm) {
  const cJSON *field = cJSON_GetObjectItem(var_obj, key);
  const char *value = cJSON_IsString(field) ? field->valuestring : NULL;

  if (value == NULL ||
      shnext_asm_value_to_bytes(value, out_bytes, out_len) != 0) {
    *is_asm = true;
    *out_len = 0;
  }
}

static int shnext_parse_variable(const cJSON *var_obj, aniketos_patch_t *patch) {
  if (var_obj == NULL || !cJSON_IsObject(var_obj)) {
    return -1;
  }

  memset(patch, 0, sizeof(*patch));

  const cJSON *offset_field = cJSON_GetObjectItem(var_obj, "offset");
  if (offset_field == NULL || !cJSON_IsNumber(offset_field)) {
    return -1;
  }
  const double offset = offset_field->valuedouble;
  if (!(offset >= 0.0) || offset >= 18446744073709551616.0) {
    return -1;
  }
  patch->offset = (uint64_t)offset;

  shnext_parse_patch_value(var_obj, "newValue", patch->on, &patch->on_len,
                           &patch->is_asm);
  shnext_parse_patch_value(var_obj, "defaultValue", patch->off,
                           &patch->off_len, &patch->is_asm);

  return 0;
}

static int shnext_decrypt_patch_entry(const char *b64_blob, int entry_index,
                                      cJSON **out) {
  unsigned char *raw = NULL;
  size_t raw_len = 0;
  uint8_t key[32];
  uint8_t iv[16];
  uint8_t *plain = NULL;
  size_t plain_len = 0;
  uint8_t *json_buf = NULL;
  size_t json_len = 0;

  *out = NULL;
  if (b64_blob == NULL) {
    return -1;
  }

  raw = base64_decode((const unsigned char *)b64_blob, strlen(b64_blob),
                      &raw_len);
  if (raw == NULL || raw_len == 0 || (raw_len % AES_BLOCKLEN) != 0) {
    if (raw != NULL) {
      aniketos_cheat_secure_zero(raw, raw_len);
    }
    free(raw);
    return -1;
  }

  shnext_get_entry_key_iv(entry_index, key, iv);

  if (shnext_aes256_cbc_decrypt(raw, raw_len, key, iv, &plain, &plain_len) <
      0) {
    aniketos_cheat_secure_zero(raw, raw_len);
    aniketos_cheat_secure_zero(key, sizeof(key));
    aniketos_cheat_secure_zero(iv, sizeof(iv));
    free(raw);
    return -1;
  }
  aniketos_cheat_secure_zero(raw, raw_len);
  free(raw);

  if (shnext_deflate_decompress(plain, plain_len, &json_buf, &json_len) < 0) {
    aniketos_cheat_secure_zero(plain, plain_len);
    aniketos_cheat_secure_zero(key, sizeof(key));
    aniketos_cheat_secure_zero(iv, sizeof(iv));
    free(plain);
    return -1;
  }
  aniketos_cheat_secure_zero(plain, plain_len);
  free(plain);

  uint8_t *resized_json = (uint8_t *)realloc(json_buf, json_len + 1);
  if (resized_json == NULL) {
    aniketos_cheat_secure_zero(json_buf, json_len);
    free(json_buf);
    aniketos_cheat_secure_zero(key, sizeof(key));
    aniketos_cheat_secure_zero(iv, sizeof(iv));
    return -1;
  }
  json_buf = resized_json;
  json_buf[json_len] = '\0';

  *out = cJSON_Parse((const char *)json_buf);
  aniketos_cheat_secure_zero(json_buf, json_len + 1);
  free(json_buf);
  aniketos_cheat_secure_zero(key, sizeof(key));
  aniketos_cheat_secure_zero(iv, sizeof(iv));

  if (*out == NULL) {
    return -1;
  }

  return 0;
}

int aniketos_cheat_parse_shnext_buffer(const char *data, size_t size,
                                       aniketos_cheat_file_t *out) {
  uint8_t *json_buf = NULL;
  size_t json_len = 0;
  cJSON *root = NULL;
  cJSON *field = NULL;
  int entry_count;

  if (out == NULL) {
    return -1;
  }
  aniketos_cheat_file_clear(out);

  if (data == NULL || size == 0) {
    return -1;
  }

  if (shnext_deflate_decompress((const uint8_t *)data, size, &json_buf,
                                &json_len) < 0) {
    return -1;
  }

  uint8_t *resized_json = (uint8_t *)realloc(json_buf, json_len + 1);
  if (resized_json == NULL) {
    aniketos_cheat_secure_zero(json_buf, json_len);
    free(json_buf);
    return -1;
  }
  json_buf = resized_json;
  json_buf[json_len] = '\0';

  root = cJSON_Parse((const char *)json_buf);
  aniketos_cheat_secure_zero(json_buf, json_len + 1);
  free(json_buf);

  if (root == NULL) {
    return -1;
  }

  field = cJSON_GetObjectItem(root, "ProcessName");
  if (cJSON_IsString(field) && field->valuestring != NULL) {
    size_t proc_name_size = 0;
    char *proc_name =
        shnext_decrypt_process_name(field->valuestring, &proc_name_size);
    if (proc_name != NULL) {
      snprintf(out->process, sizeof(out->process), "%s", proc_name);
      aniketos_cheat_secure_zero(proc_name, proc_name_size);
      free(proc_name);
    }
  }

  field = cJSON_GetObjectItem(root, "Game");
  if (cJSON_IsString(field) && field->valuestring != NULL) {
    snprintf(out->name, sizeof(out->name), "%s", field->valuestring);
  }

  cJSON *entries_arr = cJSON_GetObjectItem(root, "patchEntries");
  if (entries_arr == NULL || !cJSON_IsArray(entries_arr)) {
    shnext_clear_json_strings(root);
    cJSON_Delete(root);
    aniketos_cheat_file_clear(out);
    return -1;
  }

  entry_count = cJSON_GetArraySize(entries_arr);
  for (int i = 0; i < entry_count; ++i) {
    cJSON *entry_item = cJSON_GetArrayItem(entries_arr, i);
    if (entry_item == NULL || !cJSON_IsString(entry_item) ||
        entry_item->valuestring == NULL) {
      continue;
    }
    cJSON *entry_json = NULL;
    if (shnext_decrypt_patch_entry(entry_item->valuestring, i, &entry_json) <
        0) {
      continue;
    }

    if (aniketos_cheat_file_ensure_cheat(out) != 0) {
      shnext_clear_json_strings(entry_json);
      cJSON_Delete(entry_json);
      shnext_clear_json_strings(root);
      cJSON_Delete(root);
      aniketos_cheat_file_clear(out);
      return -1;
    }
    aniketos_cheat_entry_t *cheat = &out->cheats[out->cheat_count];
    memset(cheat, 0, sizeof(*cheat));

    cJSON *entry_field = cJSON_GetObjectItem(entry_json, "name");
    if (cJSON_IsString(entry_field) && entry_field->valuestring != NULL) {
      snprintf(cheat->name, sizeof(cheat->name), "%s",
               entry_field->valuestring);
    }

    const char *author_name = NULL;
    entry_field = cJSON_GetObjectItem(entry_json, "author");
    if (cJSON_IsString(entry_field) && entry_field->valuestring != NULL) {
      author_name = entry_field->valuestring;
      snprintf(cheat->description, sizeof(cheat->description), "by %s",
               author_name);
    }

    if (out->process[0] != '\0') {
      snprintf(cheat->module_name, sizeof(cheat->module_name), "%s",
               out->process);
    }

    cJSON *vars_arr = cJSON_GetObjectItem(entry_json, "Variables");
    const bool has_vars = cJSON_IsArray(vars_arr);
    bool vars_complete = true;
    if (has_vars) {
      const int var_count = cJSON_GetArraySize(vars_arr);
      for (int j = 0; j < var_count; ++j) {
        cJSON *var_obj = cJSON_GetArrayItem(vars_arr, j);
        if (aniketos_cheat_entry_ensure_patch(cheat) != 0) {
          vars_complete = false;
          break;
        }
        if (shnext_parse_variable(
                var_obj, &cheat->patches[cheat->patch_count]) == 0) {
          ++cheat->patch_count;
        }
      }
    }

    const bool keep =
        has_vars ? (vars_complete && cheat->patch_count > 0)
                 : cheat->name[0] != '\0';
    if (keep) {
      if (author_name != NULL) {
        aniketos_cheat_file_add_author(out, author_name);
      }
      ++out->cheat_count;
    } else {
      if (cheat->patches != NULL) {
        aniketos_cheat_secure_zero(
            cheat->patches, cheat->patch_capacity * sizeof(aniketos_patch_t));
        free(cheat->patches);
      }
      memset(cheat, 0, sizeof(*cheat));
    }

    shnext_clear_json_strings(entry_json);
    cJSON_Delete(entry_json);
  }

  shnext_clear_json_strings(root);
  cJSON_Delete(root);

  if (out->cheat_count == 0) {
    aniketos_cheat_file_clear(out);
    return -1;
  }

  return 0;
}
