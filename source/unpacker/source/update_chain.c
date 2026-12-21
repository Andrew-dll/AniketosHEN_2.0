/* Copyright (C) 2026 OnionHEN / LightningMods */

#include "update_chain.h"

#include "mc4/base64.h"
#include "sha256.h"
#include "tweetnacl.h"

#include <aniketos/version_compare.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void randombytes(unsigned char *out, unsigned long long size);
void randombytes(unsigned char *out, unsigned long long size) {
  (void)out;
  (void)size;
  abort();
}

static const char *find_field(const char *json, const char *key) {
  char pattern[24];
  const int length = snprintf(pattern, sizeof(pattern), "\"%s\"", key);
  if (!json || length <= 0 || (size_t)length >= sizeof(pattern))
    return NULL;
  for (const char *match = json; (match = strstr(match, pattern)) != NULL;
       ++match) {
    if (match != json && match[-1] == '\\')
      continue;
    const char *value = match + length;
    value += strspn(value, " \t\r\n");
    if (*value != ':')
      continue;
    return value + 1 + strspn(value + 1, " \t\r\n");
  }
  return NULL;
}

static long long parse_number_field(const char *json, const char *key) {
  const char *p = find_field(json, key);
  if (!p || *p < '0' || *p > '9')
    return -1;
  long long value = 0;
  for (; *p >= '0' && *p <= '9'; ++p) {
    value = value * 10 + (*p - '0');
    if (value >= (1LL << 53))
      return -1;
  }
  return *p != '\0' && strchr(",} \t\r\n", *p) ? value : -1;
}

static bool parse_string_field(const char *json, const char *key,
                               const char *charset, char *out, size_t size) {
  const char *p = find_field(json, key);
  if (!p || *p++ != '"')
    return false;
  const size_t length = strspn(p, charset);
  if (length == 0 || length >= size || p[length] != '"')
    return false;
  memcpy(out, p, length);
  out[length] = '\0';
  return true;
}

static const char kVersionChars[] =
    "0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ._+-";
static const char kBase64Chars[] =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/=";

static bool has_format(const char *json) {
  return parse_number_field(json, "format") >= 1;
}

bool update_chain_parse_ready(const char *json, UpdateReady *out) {
  char sig[89];
  memset(out, 0, sizeof(*out));
  const long long size = parse_number_field(json, "size");
  if (!has_format(json) || size < 1 ||
      (unsigned long long)size > ANIKETOS_UPDATE_MAX_BYTES ||
      !parse_string_field(json, "version", kVersionChars, out->version,
                          sizeof(out->version)) ||
      !parse_string_field(json, "sha256", "0123456789abcdef", out->sha256,
                          sizeof(out->sha256)) ||
      strlen(out->sha256) != UPDATE_CHAIN_SHA256_HEX ||
      !parse_string_field(json, "sig", kBase64Chars, sig, sizeof(sig)) ||
      strlen(sig) != 88)
    return false;
  size_t decoded_size = 0;
  unsigned char *decoded =
      base64_decode((const unsigned char *)sig, 88, &decoded_size);
  const bool ok = decoded && decoded_size == sizeof(out->sig);
  if (ok)
    memcpy(out->sig, decoded, sizeof(out->sig));
  free(decoded);
  out->size = (unsigned long long)size;
  return ok;
}

bool update_chain_parse_attempt(const char *json, UpdateAttempt *out) {
  memset(out, 0, sizeof(*out));
  const long long count = parse_number_field(json, "count");
  const long long failed = parse_number_field(json, "failed");
  const long long sent = parse_number_field(json, "sent");
  if (!has_format(json) || count < 0 || count > 1000 || failed < 0 ||
      failed > 1000 || (sent != 0 && sent != 1) ||
      !parse_string_field(json, "version", kVersionChars, out->version,
                          sizeof(out->version)))
    return false;
  out->count = (int)count;
  out->failed = (int)failed;
  out->sent = sent == 1;
  return true;
}

bool update_chain_format_attempt(const UpdateAttempt *attempt, char *out,
                                 size_t size) {
  const int length =
      snprintf(out, size,
               "{\"format\":%d,\"version\":\"%s\",\"count\":%d,"
               "\"failed\":%d,\"sent\":%d}\n",
               ANIKETOS_UPDATE_FORMAT, attempt->version, attempt->count,
               attempt->failed, attempt->sent ? 1 : 0);
  return length > 0 && (size_t)length < size;
}

static bool is_development_version(const char *version) {
  return !version || !version[0] || strstr(version, "dirty") ||
         strstr(version, "unknown");
}

bool update_chain_wanted(const char *own_version, const UpdateReady *ready) {
  return ready && ready->version[0] && !is_development_version(own_version) &&
         strpbrk(ready->version, "0123456789") &&
         aniketos_version_compare(ready->version, own_version) > 0;
}

static bool contains_text(const uint8_t *data, size_t size, const char *text) {
  const size_t length = strlen(text);
  if (length == 0 || length > size)
    return false;
  for (size_t i = 0; i <= size - length; ++i)
    if (data[i] == (uint8_t)text[0] && memcmp(data + i, text, length) == 0)
      return true;
  return false;
}

static bool signature_ok(const UpdateReady *ready, const uint8_t *pubkey) {
  uint8_t signed_message[64 + 160];
  uint8_t scratch[sizeof(signed_message)];
  const int length =
      snprintf((char *)signed_message + 64, sizeof(signed_message) - 64,
               ANIKETOS_UPDATE_SIGNED_FORMAT, ready->version, ready->size,
               ready->sha256);
  if (length <= 0 || (size_t)length >= sizeof(signed_message) - 64)
    return false;
  memcpy(signed_message, ready->sig, 64);
  unsigned long long message_length = 0;
  return crypto_sign_open(scratch, &message_length, signed_message,
                          64 + (unsigned long long)length, pubkey) == 0;
}

static bool sha256_ok(const uint8_t *data, size_t size, const char *hex) {
  static const char kHex[] = "0123456789abcdef";
  SHA256_CTX ctx;
  uint8_t digest[SHA256_BLOCK_SIZE];
  sha256_init(&ctx);
  sha256_update(&ctx, data, size);
  sha256_final(&ctx, digest);
  for (int i = 0; i < SHA256_BLOCK_SIZE; ++i)
    if (hex[2 * i] != kHex[digest[i] >> 4] ||
        hex[2 * i + 1] != kHex[digest[i] & 0x0f])
      return false;
  return true;
}

static const char *verify_staged(const UpdateChainInput *in) {
  const UpdateReady *ready = in->ready;
  char tag[sizeof(ANIKETOS_HEN_VERSION_TAG_PREFIX) + UPDATE_CHAIN_VERSION_MAX +
           1];
  snprintf(tag, sizeof(tag), "%s%s;", ANIKETOS_HEN_VERSION_TAG_PREFIX,
           ready->version);
  if (!in->pubkey)
    return "no update key in this build";
  if (!in->elf)
    return "staged ELF missing or unreadable";
  if (in->elf_size != ready->size)
    return "size differs";
  if (!sha256_ok(in->elf, in->elf_size, ready->sha256))
    return "SHA-256 differs";
  if (!signature_ok(ready, in->pubkey))
    return "signature invalid";
  if (in->elf_size < 4 || memcmp(in->elf, "\x7f" "ELF", 4) != 0)
    return "not an ELF";
  if (!contains_text(in->elf, in->elf_size, tag))
    return "version tag missing";
  return NULL;
}

UpdateChainAction update_chain_decide(const UpdateChainInput *in,
                                      UpdateAttempt *next, const char **why) {
  const char *reason = NULL;
  UpdateAttempt attempt = {0};
  UpdateChainAction action = UPDATE_CHAIN_NONE;

  if (!in || !in->ready) {
    reason = "no staged update";
  } else if (!update_chain_wanted(in->own_version, in->ready)) {
    reason = "staged update is not newer";
  } else if (in->skip) {
    reason = "skip_update is set";
  } else if ((reason = verify_staged(in)) != NULL) {
    action = UPDATE_CHAIN_INVALID;
  } else {
    const UpdateAttempt *last =
        in->attempt && strcmp(in->attempt->version, in->ready->version) == 0
            ? in->attempt
            : NULL;
    snprintf(attempt.version, sizeof(attempt.version), "%s",
             in->ready->version);
    attempt.count = last ? last->count : 0;
    attempt.failed = last ? last->failed : 0;
    if (last && last->sent &&
        (in->previous_cut_short || last->count >= UPDATE_CHAIN_MAX_SILENT)) {
      ++attempt.failed;
      attempt.count = 0;
      attempt.sent = false;
      action = attempt.failed >= UPDATE_CHAIN_MAX_FAILED ? UPDATE_CHAIN_REJECT
                                                         : UPDATE_CHAIN_PAUSE;
      reason = action == UPDATE_CHAIN_REJECT ? "did not start twice in a row"
                                             : "did not start last time";
    } else {
      ++attempt.count;
      attempt.sent = true;
      action = UPDATE_CHAIN_SEND;
      reason = "verified";
    }
  }
  if (why)
    *why = reason;
  if (next)
    *next = attempt;
  return action;
}
